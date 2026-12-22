import std;
import star.main_interface_types;
import star.format;
import star.game_test;
import star.input_event;
import star.json;
import star.json_codec;
import star.key_bindings;
import star.list;
import star.rect;
import star.vector;
import star.string;
import star.root;
import star.content_runtime;
import star.configuration;
import star.gui_context;
import star.widget;
import star.button_widget;
import star.button_group;
import star.text_box_widget;
import star.base_script_pane;
import star.lua;
import star.lua_root;
import star.lua_components;
import star.lua_converters;
import star.lua_game_converters;
import star.map;
import star.pane;
import star.pane_manager;
import star.registered_pane_manager;
import star.main_interface;
import star.assets;
import star.uuid;
import star.game_types;
import star.file;
import star.random;
import star.algorithm;
import star.list_widget;
import star.root_lua_bindings;
import star.player;
import star.player_factory;
import star.player_lua_bindings;
import star.quests;
import star.quest_manager;
import star.quest_descriptor;
import star.versioning_database;
import star.image_widget;
import star.image_stretch_widget;
import star.progress_widget;
import star.math_common;
import star.item;
import star.item_database;
import star.drawable;
import star.cinematic;
import star.world_server;
import star.vertical_layout;
import star.logging;
import star.widget_lua_bindings;
import star.json_extra;
import star.widget_parsing;
import star.frontend_test;
#include "gtest/gtest.h"

using namespace Star;
using namespace Star::frontend_test;

namespace {

const GameTestRegistration QUEST_TRACKER_PRESENTATION(
    "LuaQuestTracker", "EffectiveDomainOptionalValuesNativeBoundsSpringAndReload",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::create_directory(File::relative_to(overlay, "interface")));
        ASSERT_TRUE(File::create_directory(File::relative_to(overlay, "interface/questtracker")));
        ASSERT_TRUE(
            File::
                write_file(String(R"JSON({
    "incompleteObjectiveTemplate":"P[<objective>] <objective>\n",
    "completeObjectiveTemplate":"C(<objective>)\n"
  })JSON"),
                           File::relative_to(overlay,
                                             "interface/questtracker/questtracker.config.patch")));
        ASSERT_TRUE(File::write_file(String(R"JSON({"id":"zztracker","showInLog":true})JSON"),
                                     File::relative_to(overlay, "visible.questtemplate")));
        ASSERT_TRUE(
            File::write_file(String(R"JSON({"id":"zztracker-hidden","showInLog":false})JSON"),
                             File::relative_to(overlay, "hidden.questtemplate")));
        auto createdRoot = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                                       "tracker.config");
        ASSERT_TRUE(createdRoot) << createdRoot.error().what();
        auto& root = **createdRoot;
        auto configuration = root.configuration();
        ASSERT_TRUE(configuration) << configuration.error().what();
        ASSERT_TRUE(
            (*configuration)
                ->set("bindings",
                      JsonObject{{"GuiClose", JsonArray{JsonObject{{"type", "key"},
                                                                   {"value", "Esc"},
                                                                   {"mods", JsonArray{}}}}}}));
        auto context = GuiContext::create(root, {}, {});
        ASSERT_TRUE(context) << context.error().what();
        auto luaRoot = LuaRoot::create(root);
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        auto factory = root.content().get<PlayerFactory>();
        ASSERT_TRUE(factory) << factory.error().what();
        auto player = (*factory)->create();
        ASSERT_TRUE(player) << player.error().what();
        auto versions = root.content().get<VersioningDatabase>();
        ASSERT_TRUE(versions) << versions.error().what();
        JsonObject quests;
        for (auto const& templateId : {String("zztracker"), String("zztracker-hidden")}) {
            auto arc =
                QuestArcDescriptor::from_json(root,
                                              JsonObject{
                                                  {"quests",
                                                   JsonArray{
                                                       JsonObject{{"questId", templateId},
                                                                  {"templateId", templateId},
                                                                  {"parameters", JsonObject{}}}}}});
            ASSERT_TRUE(arc) << arc.error().what();
            auto storedArc = arc->disk_store(root);
            ASSERT_TRUE(storedArc) << storedArc.error().what();
            auto storedQuest =
                (*versions)->make_current_versioned_json("Quest",
                                                         JsonObject{{"state", "Active"},
                                                                    {"arc", *storedArc},
                                                                    {"arcPos", 0},
                                                                    {"parameters", JsonObject{}},
                                                                    {"money", 0},
                                                                    {"rewards", JsonArray{}},
                                                                    {"lastUpdatedOn", 0}});
            ASSERT_TRUE(storedQuest) << storedQuest.error().what();
            quests.set(templateId, storedQuest->to_json());
        }
        auto manager = (*player)->quest_manager();
        ASSERT_TRUE(
            manager->disk_load(JsonObject{{"quests", quests}, {"currentQuest", "zztracker"}}));
        auto quest = manager->get_quest("zztracker");
        ASSERT_TRUE(quest) << quest.error().what();
        JsonArray objectives{JsonArray{"Done <literal>", true}, JsonArray{"First pending", false},
                             JsonArray{"Later pending", false}};
        (*quest)->set_objective_list(objectives);
        (*quest)->set_progress(0.0f);
        (*quest)->set_compass_direction(0.0f);
        auto playerCallbacks = lua_bindings::make_player_callbacks(root, **player);
        ASSERT_TRUE(playerCallbacks) << playerCallbacks.error().what();
        auto probe = (*luaRoot)->create_context(StringList{});
        ASSERT_TRUE(probe) << probe.error().what();
        ASSERT_TRUE(probe->set_callbacks("player", *playerCallbacks));
        auto compact = probe->eval<Json>("return player.currentQuestView()");
        ASSERT_TRUE(compact) << compact.error().what();
        EXPECT_EQ(*compact, (Json(JsonObject{{"id", "zztracker"},
                                             {"objectives", objectives},
                                             {"progress", 0.0},
                                             {"compassDirection", 0.0}})));
        // A tracked active quest may deliberately be excluded from the effective UI
        // selection. Do not substitute the manual ID for the effective quest.
        manager->set_as_tracked("zztracker-hidden");
        auto hidden =
            probe->eval<Json>("return {player.currentQuestId(), player.currentQuestView() == nil}");
        ASSERT_TRUE(hidden) << hidden.error().what();
        EXPECT_EQ(*hidden, (Json(JsonArray{"zztracker-hidden", true})));
        manager->set_as_tracked("zztracker");

        auto assets = root.assets();
        ASSERT_TRUE(assets) << assets.error().what();
        auto style = (*assets)->json("/interface/questtracker/questtracker.config");
        ASSERT_TRUE(style) << style.error().what();
        auto layoutJson = style->get<JsonObject>("paneLayout");
        ASSERT_TRUE(layoutJson) << layoutJson.error().what();
        auto progressLayout = style->query("paneLayout.questProgress");
        ASSERT_TRUE(progressLayout) << progressLayout.error().what();
        auto headlessProgress = progressLayout->set("background", "");
        ASSERT_TRUE(headlessProgress) << headlessProgress.error().what();
        layoutJson->set("questProgress", *headlessProgress);
        layoutJson->erase("panefeature");
        layoutJson->erase("lblQuestObjectiveList");
        auto config = (*assets)->json("/interface/asterbound/questtracker/questtracker.config");
        ASSERT_TRUE(config) << config.error().what();
        auto paneConfig = config->as<JsonObject>();
        ASSERT_TRUE(paneConfig) << paneConfig.error().what();
        paneConfig->set("gui", *layoutJson);
        auto createdPane = ScriptTestPane::create(**context, Json(*paneConfig));
        ASSERT_TRUE(createdPane) << createdPane.error().what();
        auto pane = std::move(*createdPane);
        pane->set_anchor(PaneAnchor::BottomLeft);
        ASSERT_TRUE(pane->set_lua_root(*luaRoot));
        ASSERT_TRUE(pane->add_callbacks("player", *playerCallbacks));
        LuaCallbacks interface;
        bool hasPlayer = true;
        ASSERT_TRUE(interface.register_callback("session", [&] {
            return JsonObject{{"hasPlayer", hasPlayer}};
        }));
        ASSERT_TRUE(pane->add_callbacks("interface", interface));
        // Headless GuiContext has no font painter. Keep actual image/stretch/progress
        // widgets and a native text-capable TextBox; supply its measured bounds here.
        // Real label wrapping and pixels are covered by the renderer-backed GUI run.
        auto label = text_editor(**context, "");
        ASSERT_TRUE(label) << label.error().what();
        (*label)->set_max_width(-1);
        (*label)->set_position({-125, -3});
        (*label)->set_size({110, 45});
        ASSERT_TRUE(pane->add_child("lblQuestObjectiveList", *label));
        PaneManager panes(**context);
        ASSERT_TRUE(panes.display_pane(PaneLayer::Hud, pane, {}));
        auto publicCallbacks = pane->make_pane_callbacks();
        ASSERT_TRUE(publicCallbacks) << publicCallbacks.error().what();
        ASSERT_TRUE(probe->set_callbacks("tracker", *publicCallbacks));
        ASSERT_TRUE(probe->eval<LuaValue>("cachedWidgets = tracker.toWidget()"));
        auto frame = pane->fetch_child<ImageWidget>("imgFrame");
        auto expanded = pane->fetch_child<ImageStretchWidget>("imgFrameExpanded");
        auto progress = pane->fetch_child<ProgressWidget>("questProgress");
        auto progressFrame = pane->fetch_child<ImageWidget>("imgProgressFrame");
        auto compassFrame = pane->fetch_child<ImageWidget>("imgCompassFrame");
        ASSERT_TRUE(frame && *frame);
        ASSERT_TRUE(expanded && *expanded);
        ASSERT_TRUE(progress && *progress);
        ASSERT_TRUE(progressFrame && *progressFrame);
        ASSERT_TRUE(compassFrame && *compassFrame);
        EXPECT_EQ((*label)->get_text(), String("P[First pending] First pending\n"));
        EXPECT_TRUE((*progress)->visibility());
        EXPECT_TRUE((*compassFrame)->visibility());
        EXPECT_EQ((*progress)->drawing_offset(), (Vec2I{0, -(*frame)->size()[1]}));
        auto frameImage = (*compassFrame)->image();
        ASSERT_TRUE(frameImage) << frameImage.error().what();
        EXPECT_EQ(*frameImage, *style->get<String>("expandedCompassFrameImage"));

        // Widget hit testing uses the drawing area established by rendering. Exercise
        // real pointer boundaries in the GL smoke, not an undrawn headless widget.
        ASSERT_TRUE(pane->evaluate("storage.expanded = true"));
        ASSERT_TRUE(pane->tick(1.0f / 60));
        EXPECT_EQ((*label)->get_text(), String("C(Done <literal>)\nP[First pending] First "
                                               "pending\nP[Later pending] Later pending\n"));
        EXPECT_FALSE((*frame)->visibility());
        EXPECT_TRUE((*expanded)->visibility());
        EXPECT_EQ((*expanded)->size()[1], 55);
        EXPECT_EQ((*expanded)->relative_position(), (Vec2I{-131, -55}));
        EXPECT_EQ((*progress)->drawing_offset(), (Vec2I{0, -55}));
        (*label)->set_size({110, 75});
        ASSERT_TRUE(pane->tick(1.0f / 60));
        EXPECT_EQ((*expanded)->size()[1], 85);
        EXPECT_EQ((*expanded)->relative_position()[1], -85);
        EXPECT_EQ((*progressFrame)->drawing_offset(), (Vec2I{0, -85}));
        (*quest)->set_objective_list(JsonArray{});
        ASSERT_TRUE(pane->tick(1.0f / 60));
        EXPECT_FALSE((*label)->visibility());
        EXPECT_EQ((*expanded)->size()[1], 85);  // Empty is not absent.
        (*quest)->set_objective_list({});
        (*quest)->set_progress({});
        (*quest)->set_compass_direction({});
        ASSERT_TRUE(pane->tick(1.0f / 60));
        EXPECT_EQ((*label)->get_text(), String(""));
        EXPECT_FALSE((*progress)->visibility());
        EXPECT_FALSE((*compassFrame)->visibility());
        auto absent = probe->eval<Json>("return player.currentQuestView()");
        ASSERT_TRUE(absent) << absent.error().what();
        EXPECT_EQ(*absent, (Json(JsonObject{{"id", "zztracker"}})));
        (*quest)->set_objective_list(
            JsonArray{JsonArray{"First complete", true}, JsonArray{"Second complete", true}});
        ASSERT_TRUE(pane->tick(1.0f / 60));
        ASSERT_TRUE(pane->evaluate("storage.expanded = false"));
        ASSERT_TRUE(pane->tick(1.0f / 60));
        EXPECT_EQ((*label)->get_text(), String("C(First complete)\n"));
        auto close = pane->send_event(KeyDownEvent{Key::Escape, KeyMod::NoMod});
        ASSERT_TRUE(close) << close.error().what();
        EXPECT_FALSE(*close);
        EXPECT_FALSE(pane->is_dismissed());
        (*quest)->set_compass_direction(0.0f);
        ASSERT_TRUE(pane->tick(1.0f / 60));
        auto compactCompass = (*compassFrame)->image();
        ASSERT_TRUE(compactCompass) << compactCompass.error().what();
        EXPECT_EQ(*compactCompass, *style->get<String>("compassFrameImage"));

        auto acceleration = style->get<float>("compassAcceleration");
        auto friction = style->get<float>("compassFriction");
        ASSERT_TRUE(acceleration && friction);
        float direction = 0, speed = 0;
        for (float target : {6.2f, 0.01f, 3.2f, -3.2f, 0.0f}) {
            (*quest)->set_compass_direction(target);
            for (int step = 0; step < 13; ++step) {
                float diff =
                    positive_mod(target - direction, static_cast<float>(std::numbers::pi) * 2);
                if (std::abs(diff) < *acceleration && std::abs(speed) < *acceleration) {
                    speed = 0;
                    direction = target;
                } else {
                    if (std::abs(diff) > std::numbers::pi)
                        diff -= std::copysign(2 * std::numbers::pi, diff);
                    float ratio = std::abs(diff) / std::numbers::pi;
                    float change = *acceleration * ratio;
                    speed += std::copysign(change, diff);
                    speed -= speed * *friction;
                    direction += speed;
                }
                // One in-motion reload covers continuity; the other directions exercise
                // the same spring without repeating asset/engine reconstruction.
                if (target == 3.2f && step == 6) {
                    auto beforeReload =
                        pane->evaluate("assert(storage.compassSpeed ~= 0); return "
                                       "{storage.compassDirection, storage.compassSpeed}");
                    ASSERT_TRUE(beforeReload && *beforeReload);
                    ASSERT_TRUE(root.reload());
                    auto afterReload =
                        pane->evaluate("return {storage.compassDirection, storage.compassSpeed}");
                    ASSERT_TRUE(afterReload && *afterReload);
                    EXPECT_EQ(**afterReload, **beforeReload);
                }
                ASSERT_TRUE(pane->tick(step % 2 ? 0.001f : 0.1f));
                auto state =
                    pane->evaluate("return {storage.compassDirection, storage.compassSpeed}");
                ASSERT_TRUE(state && *state);
                EXPECT_EQ(**state, (Json(JsonArray{direction, speed})));
            }
        }
        (*quest)->set_compass_direction({});
        ASSERT_TRUE(pane->evaluate("storage.expanded = true"));
        ASSERT_TRUE(pane->tick(1.0f / 60));
        auto spring = pane->evaluate("return {storage.compassDirection, storage.compassSpeed}");
        ASSERT_TRUE(spring && *spring);
        hasPlayer = false;
        ASSERT_TRUE(pane->tick(1.0f / 60));
        EXPECT_FALSE(pane->visibility());
        EXPECT_FALSE((*frame)->active());
        EXPECT_FALSE((*expanded)->active());
        EXPECT_FALSE((*progressFrame)->active());
        EXPECT_FALSE((*compassFrame)->active());
        // The same native object/children and escaped callbacks survive a domain
        // rebind, no-quest interval and script reload, as session overlays require.
        auto replacement = (*factory)->create();
        ASSERT_TRUE(replacement) << replacement.error().what();
        auto replacementCallbacks = lua_bindings::make_player_callbacks(root, **replacement);
        ASSERT_TRUE(replacementCallbacks) << replacementCallbacks.error().what();
        ASSERT_TRUE(pane->dismissed());
        ASSERT_TRUE(pane->remove_callbacks("player"));
        ASSERT_TRUE(pane->add_callbacks("player", *replacementCallbacks));
        hasPlayer = true;
        ASSERT_TRUE(pane->displayed());
        ASSERT_TRUE(root.reload());
        ASSERT_TRUE(pane->tick(1.0f / 60));
        EXPECT_FALSE(pane->visibility());
        auto restoredSpring =
            pane->evaluate("return {storage.compassDirection, storage.compassSpeed}");
        ASSERT_TRUE(restoredSpring && *restoredSpring);
        EXPECT_EQ(**restoredSpring, **spring);
        auto retainedPublicHandle =
            probe->eval<Json>("return {tracker.isDisplayed(), cachedWidgets.active('imgFrame'), "
                              "cachedWidgets.active('imgFrameExpanded')}");
        ASSERT_TRUE(retainedPublicHandle) << retainedPublicHandle.error().what();
        EXPECT_EQ(*retainedPublicHandle, (Json(JsonArray{true, false, false})));
        ASSERT_TRUE(pane->dismissed());
        ASSERT_TRUE(pane->remove_callbacks("player"));
        ASSERT_TRUE(pane->add_callbacks("player", *playerCallbacks));
        ASSERT_TRUE(pane->displayed());
        ASSERT_TRUE(pane->tick(1.0f / 60));
        EXPECT_TRUE(pane->visibility());
        EXPECT_EQ(pane->fetch_child<ImageWidget>("imgFrame")->get(), frame->get());
        EXPECT_EQ((*label)->get_text(), String("C(First complete)\nC(Second complete)\n"));
        auto retainedExpanded = probe->eval<bool>("return cachedWidgets.active('imgFrameExpanded') "
                                                  "and not cachedWidgets.active('imgFrame')");
        ASSERT_TRUE(retainedExpanded) << retainedExpanded.error().what();
        EXPECT_TRUE(*retainedExpanded);
        ASSERT_TRUE((*quest)->fail());
        ASSERT_TRUE(pane->tick(1.0f / 60));
        EXPECT_FALSE(pane->visibility());
        auto finished =
            probe->eval<Json>("return {player.currentQuestId(), player.currentQuestView() == nil}");
        ASSERT_TRUE(finished) << finished.error().what();
        EXPECT_EQ(*finished, (Json(JsonArray{"zztracker", true})));
        ASSERT_TRUE(panes.dismiss_all_panes());
    });

const GameTestRegistration QUEST_LOG_PRESENTATION(
    "LuaQuestLog", "StableSelectionReadOrderPresentationDeltasReplacementReloadAndPlayerScope",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(String(R"LUA(
    function mutate()
      quest.setTitle("Changed title")
      quest.setText("Changed body")
      quest.setPortrait("Objective", {{line={{1,2},{5,9}},width=2}})
      quest.setPortrait("QuestStarted", {{line={{3,4},{6,8}},width=1}})
      quest.setPortraitTitle("Objective", "Changed portrait")
      quest.addReward({name="dirtmaterial",count=1})
    end
    function unchanged()
      quest.setTitle("Changed title")
      quest.setText("Changed body")
      quest.setPortrait("Objective", {{line={{1,2},{5,9}},width=2}})
      quest.setPortrait("QuestStarted", {{line={{3,4},{6,8}},width=1}})
      quest.setPortraitTitle("Objective", "Changed portrait")
    end
    function textOnly() quest.setText("Text-only change") end
    function clearPortrait() quest.setPortrait("Objective", nil) end
    function enableAbandonError() storage.failAbandon = true end
    function questFail(abandoned)
      if abandoned and storage.failAbandon then error("questlog abandon regression") end
    end
  )LUA"),
                                     File::relative_to(overlay, "zzlog.lua")));
        for (auto const& id : {String("zzlog-a"), String("zzlog-b"), String("zzlog-side"),
                               String("zzlog-complete"), String("zzlog-hidden")}) {
            Json config = JsonObject{{"id", id},
                                     {"title", "Duplicate"},
                                     {"text", id},
                                     {"mainQuest", id == "zzlog-a" || id == "zzlog-b"},
                                     {"script", "/zzlog.lua"},
                                     {"canBeAbandoned", id != "zzlog-a"},
                                     {"showInLog", id != "zzlog-hidden"}};
            auto printed = config.print_json();
            ASSERT_TRUE(printed) << printed.error().what();
            ASSERT_TRUE(
                File::write_file(*printed, File::relative_to(overlay, id + ".questtemplate")));
        }
        auto createdRoot = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                                       "questlog.config");
        ASSERT_TRUE(createdRoot) << createdRoot.error().what();
        auto& root = **createdRoot;
        class Errors : public LogSink {
        public:
            Errors() {
                set_level(LogLevel::Error);
            }
            std::expected<void, StarException> log(std::string_view message, LogLevel) override {
                messages.emplace_back(message);
                return {};
            }
            std::vector<std::string> messages;
        };
        auto errors = std::make_shared<Errors>();
        root.logger().add_sink(errors);
        auto configuration = root.configuration();
        ASSERT_TRUE(configuration);
        ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
        auto context = GuiContext::create(root, {}, {});
        ASSERT_TRUE(context) << context.error().what();
        auto luaRoot = LuaRoot::create(root);
        ASSERT_TRUE(luaRoot) << luaRoot.error().what();
        auto factory = root.content().get<PlayerFactory>();
        ASSERT_TRUE(factory) << factory.error().what();
        auto player = (*factory)->create();
        ASSERT_TRUE(player) << player.error().what();
        auto versions = root.content().get<VersioningDatabase>();
        ASSERT_TRUE(versions) << versions.error().what();
        auto items = root.content().get<ItemDatabase>();
        ASSERT_TRUE(items) << items.error().what();
        auto reward = (*items)->from_json(
            JsonObject{{"name", "dirtmaterial"}, {"count", 2003}, {"parameters", JsonObject{}}});
        ASSERT_TRUE(reward && *reward);
        auto rewardStore = (*items)->disk_store(*reward);
        ASSERT_TRUE(rewardStore) << rewardStore.error().what();
        Json portrait =
            JsonObject{{"line", JsonArray{JsonArray{2, 3}, JsonArray{7, 11}}}, {"width", 1}};
        JsonObject storedQuests;
        int updated = 0;
        for (auto const& id : {String("zzlog-a"), String("zzlog-side"), String("zzlog-b"),
                               String("zzlog-complete"), String("zzlog-hidden")}) {
            auto arc =
                QuestArcDescriptor::from_json(root,
                                              JsonObject{{"quests",
                                                          JsonArray{JsonObject{{"questId", id},
                                                                               {"templateId", id},
                                                                               {"parameters",
                                                                                JsonObject{}}}}}});
            ASSERT_TRUE(arc) << arc.error().what();
            auto storedArc = arc->disk_store(root);
            ASSERT_TRUE(storedArc) << storedArc.error().what();
            auto stored =
                (*versions)
                    ->make_current_versioned_json("Quest",
                                                  JsonObject{{"state", id == "zzlog-complete"
                                                                           ? Json("Complete")
                                                                           : Json("Active")},
                                                             {"arc", *storedArc},
                                                             {"arcPos", 0},
                                                             {"parameters", JsonObject{}},
                                                             {"money", 0},
                                                             {"lastUpdatedOn", ++updated},
                                                             {"rewards", JsonArray{*rewardStore,
                                                                                   *rewardStore}},
                                                             {"portraits",
                                                              JsonObject{{"Objective",
                                                                          JsonArray{portrait}},
                                                                         {"QuestStarted",
                                                                          JsonArray{portrait}}}},
                                                             {"portraitTitles",
                                                              JsonObject{{"Objective", id}}}});
            ASSERT_TRUE(stored) << stored.error().what();
            storedQuests.set(id, stored->to_json());
        }
        auto domain = (*player)->quest_manager();
        ASSERT_TRUE(
            domain->disk_load(JsonObject{{"quests", storedQuests}, {"currentQuest", "zzlog-b"}}));
        auto playerCallbacks = lua_bindings::make_player_callbacks(root, **player);
        ASSERT_TRUE(playerCallbacks) << playerCallbacks.error().what();
        auto probe = (*luaRoot)->create_context(StringList{});
        ASSERT_TRUE(probe) << probe.error().what();
        ASSERT_TRUE(probe->set_callbacks("player", *playerCallbacks));
        auto entries = probe->eval<Json>(
            "local s = player.questLogEntries(false); return "
            "{s.entries[1].id,s.entries[2].id,s.entries[3].id,#s.entries,s.current}");
        ASSERT_TRUE(entries) << entries.error().what();
        EXPECT_EQ(*entries, (Json(JsonArray{"zzlog-a", "zzlog-side", "zzlog-b", 3, "zzlog-b"})));
        auto blocked = probe->eval<Json>("return "
                                         "{player.abandonQuest('zzlog-a'),player.abandonQuest('"
                                         "missing'),player.abandonQuest('zzlog-complete')}");
        ASSERT_TRUE(blocked) << blocked.error().what();
        EXPECT_EQ(*blocked, (Json(JsonArray{false, false, false})));

        auto assets = root.assets();
        ASSERT_TRUE(assets);
        auto config = (*assets)->json("/interface/asterbound/questlog/questlog.config");
        ASSERT_TRUE(config) << config.error().what();
        auto paneConfig = config->as<JsonObject>();
        ASSERT_TRUE(paneConfig);
        paneConfig->set("gui", JsonObject{});
        auto createdPane = ScriptTestPane::create(**context, *paneConfig);
        ASSERT_TRUE(createdPane) << createdPane.error().what();
        auto pane = std::move(*createdPane);
        pane->set_anchor(PaneAnchor::BottomLeft);
        ASSERT_TRUE(pane->set_lua_root(*luaRoot));
        ASSERT_TRUE(pane->add_callbacks("player", *playerCallbacks));
        for (auto const& name :
             {String("lblQuestTitle"), String("lblQuestBody"), String("lblPortraitTitle")}) {
            auto text = text_editor(**context, "");
            ASSERT_TRUE(text);
            (*text)->set_max_width(-1);
            ASSERT_TRUE(pane->add_child(name, *text));
        }
        for (auto const& name : {String("btnToggleTracking"), String("btnAbandon")}) {
            auto button = ButtonWidget::create(**context);
            ASSERT_TRUE(button);
            ASSERT_TRUE(pane->add_child(name, *button));
        }
        for (auto const& name : {String("imgPortrait"), String("imgPolaroid"),
                                 String("imgPolaroidBack"), String("lblRewards")}) {
            auto image = ImageWidget::create(**context, "");
            ASSERT_TRUE(image);
            ASSERT_TRUE(pane->add_child(name, *image));
        }
        // Native ItemGrid construction requires renderInit even with empty slot art.
        // Real grid stacking, capacity and tooltips are exercised by the GL smoke.
        auto group = std::make_shared<ButtonGroupWidget>(**context);
        for (auto const& entry :
             {std::pair{0, String("inProgress")}, std::pair{1, String("completed")}}) {
            auto button = ButtonWidget::create(**context);
            ASSERT_TRUE(button);
            (*button)->set_data(entry.second);
            ASSERT_TRUE((*button)->set_button_group(group, entry.first));
            ASSERT_TRUE(group->add_child(entry.second, *button));
        }
        ASSERT_TRUE(group->select(0));
        ASSERT_TRUE(pane->add_child("filter", group));
        auto scroll = std::make_shared<Widget>(**context);
        auto layout = std::make_shared<VerticalLayout>(**context);
        layout->set_fill_down(true);
        auto schema = Json::parse_json(R"JSON({
    "spacing":[0,1],"memberSize":[150,19],
    "listTemplate":{
      "lblQuestEntry":{"type":"textbox","maxWidth":-1},
      "imgPortrait":{"type":"image","file":""},
      "imgNew":{"type":"image","file":""},
      "imgTracked":{"type":"image","file":""},
      "imgCurrent":{"type":"image","file":""}
    }
  })JSON");
        ASSERT_TRUE(schema);
        for (auto const& name : {String("mainQuestList"), String("sideQuestList")}) {
            auto list = ListWidget::create(**context, *schema);
            ASSERT_TRUE(list);
            (*list)->set_position({0, name == "mainQuestList" ? 3 : 1});
            (*list)->register_member_callback("lblQuestEntry",
                                              [](Widget&) -> std::expected<void, StarException> {
                                                  return {};
                                              });
            (*list)->set_callback([&, name](Widget&) -> std::expected<void, StarException> {
                auto called = pane->call(name, {});
                if (!called)
                    return std::unexpected(std::move(called.error()));
                return {};
            });
            ASSERT_TRUE(layout->add_child(name, *list));
        }
        auto mainHeader = std::make_shared<Widget>(**context);
        auto sideHeader = std::make_shared<Widget>(**context);
        mainHeader->set_position({0, 4});
        sideHeader->set_position({0, 2});
        mainHeader->set_size({100, 15});
        sideHeader->set_size({100, 15});
        ASSERT_TRUE(layout->add_child("mainQuestHeader", mainHeader));
        ASSERT_TRUE(layout->add_child("sideQuestHeader", sideHeader));
        ASSERT_TRUE(scroll->add_child("verticalLayout", layout));
        ASSERT_TRUE(pane->add_child("scrollArea", scroll));
        PaneManager panes(**context);
        ASSERT_TRUE(panes.display_pane(PaneLayer::Window, pane, {}));
        auto main = pane->fetch_child<ListWidget>("scrollArea.verticalLayout.mainQuestList");
        auto side = pane->fetch_child<ListWidget>("scrollArea.verticalLayout.sideQuestList");
        auto body = pane->fetch_child<TextBoxWidget>("lblQuestBody");
        auto portraitTitle = pane->fetch_child<TextBoxWidget>("lblPortraitTitle");
        ASSERT_TRUE(main && *main && side && *side && body && *body && portraitTitle &&
                    *portraitTitle);
        ASSERT_EQ((*main)->list_size(), 2u);
        ASSERT_EQ((*side)->list_size(), 1u);
        EXPECT_EQ((*main)->item_at(0)->data(), Json("zzlog-a"));
        EXPECT_EQ((*main)->item_at(1)->data(), Json("zzlog-b"));
        ASSERT_TRUE((*main)->selected_widget());
        EXPECT_EQ((*main)->selected_widget()->data(), Json("zzlog-b"));
        EXPECT_EQ((*body)->get_text(), String("zzlog-b"));
        auto selectedQuest = domain->get_quest("zzlog-b");
        auto lockedQuest = domain->get_quest("zzlog-a");
        ASSERT_TRUE(selectedQuest && lockedQuest);
        EXPECT_FALSE((*selectedQuest)->unread());
        EXPECT_TRUE((*lockedQuest)->unread());
        ASSERT_TRUE(pane->tick(1.0f / 60));
        auto compact = probe->eval<Json>(
            "local q = player.questLogDetails('zzlog-b'); local s = "
            "player.questLogDetails('zzlog-b',q.revision,q.portraitRevision,q.rewardsRevision)"
            "; return {s.title == nil,s.rewards == nil,s.portrait == nil,s.active,s.tracked}");
        ASSERT_TRUE(compact) << compact.error().what();
        EXPECT_EQ(*compact, (Json(JsonArray{true, true, true, true, true})));
        ASSERT_TRUE((*main)->clear_selected());
        EXPECT_EQ((*body)->get_text(), String(""));
        ASSERT_TRUE((*side)->set_selected(0));
        EXPECT_FALSE((*main)->selected_widget());
        EXPECT_EQ((*body)->get_text(), String("zzlog-side"));
        ASSERT_TRUE(pane->call("btnToggleTracking", {}));
        EXPECT_EQ(domain->tracked_quest_id(), std::optional<String>("zzlog-side"));
        ASSERT_TRUE(pane->call("btnToggleTracking", {}));
        EXPECT_FALSE(domain->tracked_quest_id());
        ASSERT_TRUE((*main)->set_selected(0));
        EXPECT_FALSE((*side)->selected_widget());
        EXPECT_FALSE((*lockedQuest)->unread());
        ASSERT_TRUE(pane->call("btnAbandon", {}));
        EXPECT_TRUE(domain->is_active("zzlog-a"));
        {
            auto storage = File::ephemeral_file(root.random());
            ASSERT_TRUE(storage) << storage.error().what();
            auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
            ASSERT_TRUE(world) << world.error().what();
            auto closeWorld = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
            ASSERT_TRUE((*lockedQuest)->init(**player, **world, {}));
            auto uninitQuest = make_scope_exit([&] { EXPECT_TRUE((*lockedQuest)->uninit()); });
            auto failingQuest = domain->get_quest("zzlog-side");
            ASSERT_TRUE(failingQuest);
            ASSERT_TRUE((*failingQuest)->init(**player, **world, {}));
            auto uninitFailingQuest =
                make_scope_exit([&] { EXPECT_TRUE((*failingQuest)->uninit()); });
            ASSERT_TRUE((*failingQuest)->call_script("enableAbandonError", {}));
            ASSERT_TRUE(probe->eval<LuaValue>("player.abandonQuest('zzlog-side')"));
            EXPECT_EQ((*failingQuest)->state(), QuestState::Failed);
            ASSERT_EQ(errors->messages.size(), 1u);
            EXPECT_NE(errors->messages.front().find("questlog abandon regression"),
                      std::string::npos);
            auto before = (*lockedQuest)->presentation_revision();
            ASSERT_TRUE((*lockedQuest)->call_script("mutate", {}));
            EXPECT_NE((*lockedQuest)->presentation_revision(), before);
            ASSERT_TRUE(pane->tick(1.0f / 60));
            EXPECT_EQ((*body)->get_text(), String("Changed body"));
            EXPECT_EQ((*portraitTitle)->get_text(), String("Changed portrait"));
            auto after = (*lockedQuest)->presentation_revision();
            ASSERT_TRUE((*lockedQuest)->call_script("unchanged", {}));
            EXPECT_EQ((*lockedQuest)->presentation_revision(), after);
            ASSERT_TRUE(pane->tick(1.0f / 60));
            ASSERT_TRUE(probe->eval<LuaValue>("prior = player.questLogDetails('zzlog-a')"));
            ASSERT_TRUE((*lockedQuest)->call_script("textOnly", {}));
            ASSERT_TRUE(pane->tick(1.0f / 60));
            EXPECT_EQ((*body)->get_text(), String("Text-only change"));
            auto delta = probe->eval<Json>("local "
                                           "q=player.questLogDetails('zzlog-a',prior.revision,"
                                           "prior.portraitRevision,prior.rewardsRevision); return "
                                           "{q.text,q.rewards==nil,q.portrait==nil}");
            ASSERT_TRUE(delta) << delta.error().what();
            EXPECT_EQ(*delta, (Json(JsonArray{"Text-only change", true, true})));
            ASSERT_TRUE(pane->call("filter", {}));
            auto row = (*main)->selected_widget()->fetch_child<TextBoxWidget>("lblQuestEntry");
            ASSERT_TRUE(row && *row);
            EXPECT_EQ((*row)->get_text(), String("Changed title"));
            auto parsed = probe->eval<Json>("local q=player.questLogDetails('zzlog-a'); return "
                                            "{q.portrait[1].line,q.portraitTitle}");
            ASSERT_TRUE(parsed) << parsed.error().what();
            EXPECT_EQ(*parsed, (Json(JsonArray{JsonArray{JsonArray{1, 2}, JsonArray{5, 9}},
                                               "Changed portrait"})));
            ASSERT_TRUE(probe->eval<LuaValue>("prior = player.questLogDetails('zzlog-a')"));
            ASSERT_TRUE((*lockedQuest)->call_script("clearPortrait", {}));
            ASSERT_TRUE(pane->tick(1.0f / 60));
            auto polaroid = pane->fetch_child("imgPolaroid");
            ASSERT_TRUE(polaroid && *polaroid);
            EXPECT_FALSE((*polaroid)->visibility());
            EXPECT_EQ((*portraitTitle)->get_text(), String(""));
            auto portraitDelta = probe->eval<Json>(
                "local "
                "q=player.questLogDetails('zzlog-a',prior.revision,prior.portraitRevision,prior."
                "rewardsRevision); "
                "return {q.title==nil,q.text==nil,q.portraitTitle,q.portrait==nil,q.rewards==nil}");
            ASSERT_TRUE(portraitDelta) << portraitDelta.error().what();
            EXPECT_EQ(*portraitDelta, (Json(JsonArray{true, true, "", true, true})));
        }

        // Stable identity, not title, survives reordered native rows. Replacing a
        // Quest allocation with the same ID must also invalidate revision caches.
        auto storedA = VersionedJson::from_json(storedQuests["zzlog-a"]);
        ASSERT_TRUE(storedA) << storedA.error().what();
        auto aData = storedA->content.as<JsonObject>();
        ASSERT_TRUE(aData);
        aData->set("text", "Replacement body");
        aData->set("portraitTitles", JsonObject{{"Objective", "Replacement portrait"}});
        aData->set("lastUpdatedOn", 100);
        aData->set("rewards", JsonArray{});
        auto replacementA = (*versions)->make_current_versioned_json("Quest", *aData);
        ASSERT_TRUE(replacementA);
        storedQuests.set("zzlog-a", replacementA->to_json());
        domain->set_as_tracked("zzlog-b");
        auto oldRevision = (*lockedQuest)->presentation_revision();
        ASSERT_TRUE(
            domain->disk_load(JsonObject{{"quests", storedQuests}, {"currentQuest", "zzlog-b"}}));
        auto newA = domain->get_quest("zzlog-a");
        ASSERT_TRUE(newA);
        EXPECT_NE((*newA)->presentation_revision(), oldRevision);
        ASSERT_TRUE(pane->call("filter", {}));
        ASSERT_TRUE((*main)->selected_widget());
        EXPECT_EQ((*main)->selected_widget()->data(), Json("zzlog-a"));
        EXPECT_EQ((*main)->item_at(0)->data(), Json("zzlog-b"));
        EXPECT_EQ((*body)->get_text(), String("Replacement body"));
        EXPECT_EQ((*portraitTitle)->get_text(), String("Replacement portrait"));
        auto clearedRewards = probe->eval<bool>(
            "local q=player.questLogDetails('zzlog-a'); return q.rewards~=nil and #q.rewards==0");
        ASSERT_TRUE(clearedRewards) << clearedRewards.error().what();
        EXPECT_TRUE(*clearedRewards);
        ASSERT_TRUE(pane->dismissed());
        ASSERT_TRUE(pane->displayed());
        EXPECT_EQ((*body)->get_text(), String("Replacement body"));
        ASSERT_TRUE(root.reload());
        ASSERT_TRUE(pane->tick(1.0f / 60));
        EXPECT_EQ((*body)->get_text(), String("Replacement body"));
        ASSERT_TRUE(group->select(1));
        ASSERT_TRUE(pane->call("filter", {}));
        EXPECT_EQ((*body)->get_text(), String(""));
        ASSERT_EQ((*side)->list_size(), 1u);
        EXPECT_EQ((*side)->item_at(0)->data(), Json("zzlog-complete"));
        ASSERT_TRUE((*side)->set_selected(0));
        EXPECT_EQ((*body)->get_text(), String("zzlog-complete"));
        auto inactive =
            probe->eval<Json>("local q = player.questLogDetails('zzlog-complete'); return "
                              "{q.active,q.canAbandon,player.questLogDetails('missing') == nil}");
        ASSERT_TRUE(inactive);
        EXPECT_EQ(*inactive, (Json(JsonArray{false, false, true})));
        ASSERT_TRUE(group->select(0));
        ASSERT_TRUE(pane->call("filter", {}));
        EXPECT_EQ((*main)->selected_widget()->data(), Json("zzlog-b"));
        ASSERT_TRUE((*side)->set_selected(0));
        ASSERT_TRUE(pane->call("btnAbandon", {}));
        EXPECT_FALSE(domain->is_active("zzlog-side"));
        EXPECT_EQ((*main)->selected_widget()->data(), Json("zzlog-b"));

        // Production registration and manager retention/scope policy, using the
        // actual consumer pane and native pane stack rather than an echoed service.
        auto controller = (*luaRoot)->create_context("/interface/asterbound/ui/manager.lua");
        ASSERT_TRUE(controller);
        LuaCallbacks interface;
        ASSERT_TRUE(
            interface.register_callback("paneIdAvailable", &MainInterface::pane_id_available));
        ASSERT_TRUE(interface.register_callback("paneDisplayed", [&](String const&) {
            return pane && pane->is_displayed();
        }));
        ASSERT_TRUE(
            interface.register_callback("bindRegisteredPane",
                                        [&](String const&)
                                            -> std::expected<std::optional<LuaCallbacks>,
                                                             StarException> {
                                            if (!pane)
                                                return std::optional<LuaCallbacks>{};
                                            auto bound = pane->make_pane_callbacks();
                                            if (!bound)
                                                return std::unexpected(std::move(bound.error()));
                                            return std::optional<LuaCallbacks>(std::move(*bound));
                                        }));
        ASSERT_TRUE(
            interface.register_callback("createPane",
                                        [](String const&, Json const&,
                                           String const&) -> std::expected<void, StarException> {
                                            return std::unexpected(StarException(
                                                "Unexpected recreation of retained QuestLog"));
                                        }));
        ASSERT_TRUE(
            interface.register_callback("destroyPane",
                                        [&](String const&) -> std::expected<void, StarException> {
                                            if (pane && panes.is_displayed(pane)) {
                                                auto dismissed = panes.dismiss_pane(pane);
                                                if (!dismissed)
                                                    return std::unexpected(
                                                        std::move(dismissed.error()));
                                            }
                                            pane.reset();
                                            return {};
                                        }));
        ASSERT_TRUE(
            interface.register_callback("displayRegisteredPane",
                                        [&](String const&) -> std::expected<void, StarException> {
                                            if (panes.is_displayed(pane))
                                                return pane->show();
                                            return panes.display_pane(PaneLayer::Window, pane, {});
                                        }));
        ASSERT_TRUE(controller->set_callbacks("interface", interface));
        auto rootCallbacks = lua_bindings::make_root_callbacks(root);
        ASSERT_TRUE(rootCallbacks);
        ASSERT_TRUE(controller->set_callbacks("root", *rootCallbacks));
        ASSERT_TRUE(controller->eval<LuaValue>(R"LUA(
    definitions = {QuestLog = root.assetJson('/interface.config:panes.QuestLog')}
    session = {hasPlayer=true,inWorld=true,playerGeneration=1,worldGeneration=1}
    checkpoint = {session=session}
    manager = UiManager.new(checkpoint, definitions, session)
    manager:open('QuestLog')
  )LUA"));
        ASSERT_TRUE(panes.dismiss_pane(pane));
        ASSERT_TRUE(controller->eval<LuaValue>("manager:update()"));
        ASSERT_TRUE(pane);
        EXPECT_FALSE(panes.is_displayed(pane));
        ASSERT_TRUE(controller->eval<LuaValue>("manager:open('QuestLog')"));
        EXPECT_TRUE(panes.is_displayed(pane));
        ASSERT_TRUE(controller->eval<LuaValue>(
            "manager:suspend({hasPlayer=true,inWorld=true,playerGeneration=1,worldGeneration=2})"));
        ASSERT_TRUE(pane);
        ASSERT_TRUE(controller->eval<LuaValue>(
            "manager:suspend({hasPlayer=true,inWorld=true,playerGeneration=2,worldGeneration=2})"));
        EXPECT_FALSE(pane);
        EXPECT_EQ(errors->messages.size(), 1u);
    });

const GameTestRegistration QUEST_DIALOGS(
    "QuestDialogs", "LuaModalDecisionsReloadIdentityTemplatesAndCinema", [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::create_directory(File::relative_to(overlay, "quests")));
        auto writeJson = [&](String const& path,
                             Json const& json) -> std::expected<void, StarException> {
            auto text = json.print_json();
            if (!text)
                return std::unexpected(std::move(text.error()));
            return File::write_file(*text, File::relative_to(overlay, path));
        };
        // Real widgets and production Lua, with only renderer-dependent ItemGrid
        // omitted. Its native bag/capacity/tooltips are exercised in the GL client.
        JsonObject layout{
            {"panefeature", JsonObject{{"type", "panefeature"}, {"anchor", "bottomLeft"}}}};
        for (auto const& name :
             {String("marker"), String("lblQuestTitle"), String("lblQuestBody"),
              String("portraitTitle"), String("objectivePortraitTitle"), String("lblMoneyAmount")})
            layout.set(name,
                       JsonObject{{"type", "textbox"}, {"callback", "null"}, {"maxWidth", -1}});
        for (auto const& name : {String("portraitImage"), String("objectivePortraitImage"),
                                 String("imgPolaroid"), String("imgPolaroidBack")})
            layout.set(name, JsonObject{{"type", "image"}, {"file", ""}});
        for (auto const& name : {String("short"), String("portrait"), String("complete"),
                                 String("failed"), String("custom")}) {
            auto gui = layout;
            gui.set("marker", JsonObject{{"type", "textbox"},
                                         {"callback", "null"},
                                         {"maxWidth", -1},
                                         {"value", name}});
            if (name == "short") {
                gui.set("background", JsonObject{{"type", "background"}});
                gui.set("unusedMoney", JsonObject{{"type", "image"},
                                                  {"file", ""},
                                                  {"position", JsonArray{60, 700}}});
            }
            ASSERT_TRUE(writeJson("zzdialog-" + name + ".config",
                                  JsonObject{{"onShowSound", JsonArray{}}, {"paneLayout", gui}}));
        }
        ASSERT_TRUE(writeJson("quests/quests.config.patch",
                              JsonArray{JsonObject{{"op", "replace"},
                                                   {"path", "/defaultGuiConfigs/newQuest"},
                                                   {"value", "/zzdialog-short.config"}},
                                        JsonObject{{"op", "replace"},
                                                   {"path", "/defaultGuiConfigs/newQuestPortrait"},
                                                   {"value", "/zzdialog-portrait.config"}},
                                        JsonObject{{"op", "replace"},
                                                   {"path", "/defaultGuiConfigs/questComplete"},
                                                   {"value", "/zzdialog-complete.config"}},
                                        JsonObject{{"op", "replace"},
                                                   {"path", "/defaultGuiConfigs/questFailed"},
                                                   {"value", "/zzdialog-failed.config"}}}));
        ASSERT_TRUE(File::write_file(String(R"LUA(
    function questStart() player.setProperty("zzdialogDecision", "accept") end
    function questDecline() player.setProperty("zzdialogDecision", "decline") end
    function questCancel()
      player.setProperty("zzdialogDecision", "cancel")
      if player.getProperty("zzdialogThrow", false) then error("quest decision regression") end
    end
  )LUA"),
                                     File::relative_to(overlay, "zzdialog.lua")));
        for (auto const& id :
             {String("zzdialog-failed"), String("zzdialog-complete"), String("zzdialog-offer"),
              String("zzdialog-locked"), String("zzdialog-custom"), String("zzdialog-missing"),
              String("zzdialog-malformed")}) {
            JsonObject config{{"id", id},
                              {"title", id},
                              {"text", "Offer body"},
                              {"completionText", "Completion body"},
                              {"failureText", "Failure body"},
                              {"script", "/zzdialog.lua"},
                              {"canBeAbandoned", id != "zzdialog-locked"}};
            if (id == "zzdialog-complete") {
                config.set("completionCinema", "/zzdialog-<species>-<gender>.cinematic");
                config.set("ephemeral", true);
            }
            if (id == "zzdialog-custom")
                config.set("guiConfigs", JsonObject{{"newQuest", "/zzdialog-custom.config"},
                                                    {"questComplete", "/zzdialog-custom.config"},
                                                    {"questFailed", "/zzdialog-custom.config"}});
            if (id == "zzdialog-missing")
                config.set("completionCinema", "/zzdialog-nonexistent.cinematic");
            if (id == "zzdialog-malformed")
                config.set("completionCinema", "/zzdialog-malformed.cinematic");
            ASSERT_TRUE(writeJson(id + ".questtemplate", config));
        }
        ASSERT_TRUE(writeJson("zzdialog-malformed.cinematic", JsonObject{{"panels", 7}}));
        auto createdRoot = create_private_overlay_root(fixture.root_settings(), *directory, overlay,
                                                       "questdialogs.config");
        ASSERT_TRUE(createdRoot) << createdRoot.error().what();
        auto& root = **createdRoot;
        auto configuration = root.configuration();
        ASSERT_TRUE(configuration);
        ASSERT_TRUE(
            (*configuration)
                ->set("bindings",
                      JsonObject{{"GuiClose", JsonArray{JsonObject{{"type", "key"},
                                                                   {"value", "Esc"},
                                                                   {"mods", JsonArray{}}}}}}));
        auto context = GuiContext::create(root, {}, {});
        ASSERT_TRUE(context);
        auto factory = root.content().get<PlayerFactory>();
        ASSERT_TRUE(factory);
        auto player = (*factory)->create();
        ASSERT_TRUE(player);
        auto versions = root.content().get<VersioningDatabase>();
        ASSERT_TRUE(versions);
        auto storedQuest = [&](String const& id, String const& templateId, String const& state,
                               bool portrait) -> std::expected<Json, StarException> {
            auto arc =
                QuestArcDescriptor::from_json(root,
                                              JsonObject{
                                                  {"quests",
                                                   JsonArray{
                                                       JsonObject{{"questId", id},
                                                                  {"templateId", templateId},
                                                                  {"parameters", JsonObject{}}}}}});
            if (!arc)
                return std::unexpected(std::move(arc.error()));
            auto storedArc = arc->disk_store(root);
            if (!storedArc)
                return std::unexpected(std::move(storedArc.error()));
            JsonObject value{{"state", state},     {"arc", *storedArc},
                             {"arcPos", 0},        {"parameters", JsonObject{}},
                             {"money", 12345},     {"rewards", JsonArray{}},
                             {"lastUpdatedOn", 0}, {"showDialog", true}};
            if (portrait)
                value.set("portraits",
                          JsonObject{{"Objective",
                                      JsonArray{JsonObject{{"line", JsonArray{JsonArray{2, 3},
                                                                              JsonArray{7, 11}}},
                                                           {"width", 1}}}}});
            auto stored = (*versions)->make_current_versioned_json("Quest", value);
            if (!stored)
                return std::unexpected(std::move(stored.error()));
            return stored->to_json();
        };
        JsonObject initial;
        for (auto const& entry : {std::pair{String("zzdialog-failed"), String("Failed")},
                                  std::pair{String("zzdialog-complete"), String("Complete")},
                                  std::pair{String("zzdialog-offer"), String("Offer")}}) {
            auto stored =
                storedQuest(entry.first, entry.first, entry.second, entry.second == "Offer");
            ASSERT_TRUE(stored);
            initial.set(entry.first, *stored);
        }
        auto domain = (*player)->quest_manager();
        ASSERT_TRUE(domain->disk_load(JsonObject{{"quests", initial}}));
        auto storage = File::ephemeral_file(root.random());
        ASSERT_TRUE(storage);
        auto world = WorldServer::create(root, Vec2U(2048, 2048), std::move(*storage));
        ASSERT_TRUE(world) << world.error().what();
        auto closeWorld = make_scope_exit([&] { EXPECT_TRUE((*world)->close()); });
        ASSERT_TRUE(domain->init(**player, **world));
        auto uninitDomain = make_scope_exit([&] { EXPECT_TRUE(domain->uninit()); });
        auto failed = domain->get_quest("zzdialog-failed");
        auto complete = domain->get_quest("zzdialog-complete");
        auto offered = domain->get_quest("zzdialog-offer");
        ASSERT_TRUE(failed && complete && offered);
        auto cinemaFile =
            "zzdialog-" + (*player)->species() + "-" +
            ((*player)->gender() == Gender::Male ? String("male") : String("female")) +
            ".cinematic";
        ASSERT_TRUE(writeJson(cinemaFile,
                              JsonObject{{"panels", JsonArray{JsonObject{
                                                        {"keyframes",
                                                         JsonArray{JsonObject{{"timecode", 0}},
                                                                   JsonObject{{"timecode", 1}}}}}}},
                                         {"audio", JsonArray{}},
                                         {"suppressInput", true}}));
        // Discover the player's resolved species/gender asset before exercising
        // native fetchJson and real Cinematic::load.
        ASSERT_TRUE(root.reload());
        auto luaRoot = LuaRoot::create(root);
        ASSERT_TRUE(luaRoot);
        auto playerCallbacks = lua_bindings::make_player_callbacks(root, **player);
        ASSERT_TRUE(playerCallbacks);
        auto rootCallbacks = lua_bindings::make_root_callbacks(root);
        ASSERT_TRUE(rootCallbacks);
        auto cinematic = Cinematic::create(**context);
        ASSERT_TRUE(cinematic);
        int cinemaLoads = 0;
        PaneManager panes(**context);
        std::shared_ptr<ScriptTestPane> pane;
        LuaCallbacks interface;
        ASSERT_TRUE(
            interface.register_callback("paneIdAvailable", &MainInterface::pane_id_available));
        ASSERT_TRUE(interface.register_callback("paneLayerOccupied", [&](String const&) {
            return panes.has_pane({PaneLayer::ModalWindow});
        }));
        ASSERT_TRUE(interface.register_callback("paneDisplayed", [&](String const&) {
            return pane && pane->is_displayed();
        }));
        ASSERT_TRUE(
            interface.register_callback("bindRegisteredPane",
                                        [&](String const&)
                                            -> std::expected<std::optional<LuaCallbacks>,
                                                             StarException> {
                                            if (!pane)
                                                return std::optional<LuaCallbacks>{};
                                            auto bound = pane->make_pane_callbacks();
                                            if (!bound)
                                                return std::unexpected(std::move(bound.error()));
                                            return std::optional<LuaCallbacks>(std::move(*bound));
                                        }));
        ASSERT_TRUE(interface.register_callback("playCinematic",
                                                [&](Json const& json)
                                                    -> std::expected<void, StarException> {
                                                    auto loaded = (*cinematic)->load(json);
                                                    if (!loaded)
                                                        return std::unexpected(
                                                            std::move(loaded.error()));
                                                    ++cinemaLoads;
                                                    return {};
                                                }));
        ASSERT_TRUE(
            interface.register_callback("createPane",
                                        [&](String const&, Json config,
                                            String const&) -> std::expected<void, StarException> {
                                            auto created =
                                                ScriptTestPane::create(**context,
                                                                       std::move(config));
                                            if (!created)
                                                return std::unexpected(std::move(created.error()));
                                            pane = std::move(*created);
                                            auto button = ButtonWidget::create(**context);
                                            if (!button)
                                                return std::unexpected(std::move(button.error()));
                                            if (auto added = pane->add_child("btnDecline", *button);
                                                !added)
                                                return std::unexpected(std::move(added.error()));
                                            if (auto bound = pane->set_lua_root(*luaRoot); !bound)
                                                return std::unexpected(std::move(bound.error()));
                                            if (auto bound =
                                                    pane->add_callbacks("player", *playerCallbacks);
                                                !bound)
                                                return std::unexpected(std::move(bound.error()));
                                            return pane->add_callbacks("interface", interface);
                                        }));
        ASSERT_TRUE(
            interface.register_callback("destroyPane",
                                        [&](String const&) -> std::expected<void, StarException> {
                                            if (pane && panes.is_displayed(pane)) {
                                                auto dismissed = panes.dismiss_pane(pane);
                                                if (!dismissed)
                                                    return std::unexpected(
                                                        std::move(dismissed.error()));
                                            }
                                            pane.reset();
                                            return {};
                                        }));
        ASSERT_TRUE(
            interface.register_callback("displayRegisteredPane",
                                        [&](String const&) -> std::expected<void, StarException> {
                                            if (panes.is_displayed(pane)) {
                                                if (auto shown = pane->show(); !shown)
                                                    return std::unexpected(
                                                        std::move(shown.error()));
                                                return pane->resume_scripts();
                                            }
                                            return panes.display_pane(PaneLayer::ModalWindow, pane,
                                                                      {});
                                        }));
        auto controller = (*luaRoot)->create_context("/interface/asterbound/ui/manager.lua");
        ASSERT_TRUE(controller);
        ASSERT_TRUE(controller->set_callbacks("root", *rootCallbacks));
        ASSERT_TRUE(controller->set_callbacks("player", *playerCallbacks));
        ASSERT_TRUE(controller->set_callbacks("interface", interface));
        ASSERT_TRUE(controller->eval<LuaValue>(R"LUA(
    require "/interface/asterbound/questdialogs/pending.lua"
    session = {hasPlayer=true,inWorld=true,playerGeneration=1,worldGeneration=1}
    checkpoint = {session=session}
    manager = UiManager.new(checkpoint, {}, session)
  )LUA"));
        auto update = [&] {
            return controller->eval<LuaValue>("manager:update(); QuestDialogs.update(manager)");
        };
        auto text = [&](String const& name) {
            auto child = pane->fetch_child<TextBoxWidget>(name);
            EXPECT_TRUE(child && *child);
            return child && *child ? (*child)->get_text() : String{};
        };
        auto token = [&]() {
            return pane->config().query("questDialog.token").and_then(&Json::as<std::uint64_t>);
        };
        auto blocker = Pane::create(**context);
        ASSERT_TRUE(blocker);
        (*blocker)->set_anchor(PaneAnchor::BottomLeft);
        ASSERT_TRUE(panes.display_pane(PaneLayer::ModalWindow, *blocker, {}));
        ASSERT_TRUE(update());
        EXPECT_FALSE(pane);
        EXPECT_TRUE((*failed)->show_dialog());
        EXPECT_TRUE((*complete)->show_dialog());
        ASSERT_TRUE(panes.dismiss_pane(*blocker));
        auto checkResult = []<typename T>(std::expected<T, StarException> const& result,
                                          std::string_view operation,
                                          std::source_location at =
                                              std::source_location::current()) {
            return result ||
                   GameTest::check(false, std::string(operation) + ": " + result.error().what(),
                                   at);
        };
        if (!checkResult(domain->preview_dialog(*offered, "complete"),
                         "queue the completion preview") ||
            !checkResult(domain->preview_dialog(*offered, "failed"), "queue the failure preview"))
            return;
        auto priorityResult = controller->eval<bool>(R"LUA(
      local priority = {}
      priority[4], priority[3], priority[2], priority[1] = "preview", "failed", "offer", "offer"
      local offer = player.nextQuestDialog(priority)
      assert(offer and offer.kind == "offer" and not offer.preview, "offer wins in numerical Lua priority order")
      assert(offer.token == player.pendingQuestDialog("offer").token, "legacy offer polling reuses the token")
      local completion = player.nextQuestDialog({"complete", "failed", "offer"})
      assert(completion and completion.kind == "complete" and not completion.preview, "completion wins in a different order")
      assert(completion.token == player.pendingQuestDialog("complete").token, "legacy completion polling reuses the token")

      local preview = player.nextQuestDialog({"preview", "offer"})
      assert(preview and preview.kind == "complete" and preview.preview, "first queued preview wins")
      assert(preview.token == player.pendingQuestDialog("preview").token, "legacy preview polling reuses the token")
      assert(player.acknowledgeQuestDialog(preview.token), "acknowledge the first preview")
      assert(player.questDialogValid(preview.token), "acknowledged preview remains valid")
      local nextPreview = player.nextQuestDialog({"preview"})
      assert(nextPreview and nextPreview.kind == "failed" and nextPreview.preview, "acknowledged preview no longer wins")
      assert(player.finishQuestDialog(preview.token, "close"), "close the first preview")
      assert(player.finishQuestDialog(nextPreview.token, "close"), "close the second preview")
      assert(player.nextQuestDialog({"preview"}) == nil, "preview-only poll does not fall back to offers")
      assert(player.nextQuestDialog({}) == nil, "an empty priority has no result")
      assert(not pcall(player.nextQuestDialog, {"offer", "invalid"}), "unknown kinds fail even after a viable one")
      return true
    )LUA");
        if (!checkResult(priorityResult, "poll dialogs with explicit Lua priorities") ||
            !fixture.check((*offered)->state() == QuestState::Offer,
                           "polling and previews leave the offer pending") ||
            !fixture.check((*failed)->show_dialog(), "polling leaves the failure dialog pending") ||
            !fixture.check((*complete)->show_dialog(),
                           "polling leaves the completion dialog pending"))
            return;
        ASSERT_TRUE(update());
        ASSERT_TRUE(pane);
        EXPECT_EQ(text("marker"), String("failed"));
        EXPECT_EQ(text("lblQuestBody"), String("Failure body"));
        EXPECT_FALSE((*failed)->show_dialog());
        EXPECT_TRUE((*complete)->show_dialog());
        auto failurePane = pane;
        ASSERT_TRUE(update());
        EXPECT_EQ(pane, failurePane);
        ASSERT_TRUE(panes.dismiss_pane(pane));
        ASSERT_TRUE(update());
        EXPECT_EQ(text("marker"), String("complete"));
        EXPECT_EQ(text("lblMoneyAmount"), String("12345"));
        EXPECT_FALSE((*complete)->show_dialog());
        // Acknowledgment can remove an ephemeral quest without invalidating its
        // captured completion transaction.
        auto completionToken = token();
        ASSERT_TRUE(completionToken);
        ASSERT_TRUE(domain->update(0));
        EXPECT_FALSE(domain->has_quest("zzdialog-complete"));
        if (!checkResult(controller->eval<bool>(R"LUA(
      local pending = player.nextQuestDialog({"complete", "offer"})
      assert(pending and pending.kind == "offer", "an acknowledged ephemeral lease is not polled again")
      return true
    )LUA"),
                         "poll after the ephemeral quest retires"))
            return;
        EXPECT_TRUE(domain->dialog_valid(*completionToken));
        auto resolved = domain->dialog_cinema(*completionToken);
        ASSERT_TRUE(resolved) << resolved.error().what();
        EXPECT_EQ(resolved->get<bool>("suppressInput"), true);
        ASSERT_TRUE(pane->call("close"));
        EXPECT_TRUE((*cinematic)->suppress_input());
        EXPECT_EQ(cinemaLoads, 1);
        ASSERT_TRUE(pane->call("btnAccept"));
        EXPECT_EQ(cinemaLoads, 1);
        (*cinematic)->set_time(2);
        EXPECT_FALSE((*cinematic)->suppress_input());
        ASSERT_TRUE(panes.dismiss_pane(pane));
        ASSERT_TRUE(update());
        EXPECT_EQ(text("marker"), String("portrait"));
        auto offerToken = token();
        ASSERT_TRUE(offerToken);
        auto repeatView = domain->pending_dialog("offer");
        ASSERT_TRUE(repeatView);
        EXPECT_EQ(repeatView->get<std::uint64_t>("token"), *offerToken);
        auto objective = pane->fetch_child<ImageWidget>("objectivePortraitImage");
        ASSERT_TRUE(objective && *objective);
        EXPECT_NE((*objective)->size(), Vec2I{});
        // This is the generic centralized capability-retirement primitive, not a
        // dialog-specific reload path. Native display membership survives it.
        ASSERT_TRUE(pane->stop_scripts());
        EXPECT_TRUE(panes.is_displayed(pane));
        EXPECT_EQ((*offered)->state(), QuestState::Offer);
        ASSERT_TRUE(pane->remove_callbacks("player"));
        ASSERT_TRUE(pane->add_callbacks("player", *playerCallbacks));
        ASSERT_TRUE(controller->eval<LuaValue>("manager:open('QuestDialog')"));
        ASSERT_TRUE(pane->tick(0));
        ASSERT_TRUE(root.reload());
        ASSERT_TRUE(pane->tick(0));
        EXPECT_TRUE(domain->dialog_valid(*offerToken));
        EXPECT_EQ((*offered)->state(), QuestState::Offer);
        auto shown = pane->evaluate("return storage.shown and not storage.finished");
        ASSERT_TRUE(shown && *shown);
        EXPECT_EQ(**shown, Json(true));
        ASSERT_TRUE(pane->call("btnAccept"));
        EXPECT_EQ((*offered)->state(), QuestState::Offer);
        ASSERT_TRUE(panes.dismiss_pane(pane));
        EXPECT_EQ((*offered)->state(), QuestState::Active);
        auto duplicate = domain->finish_dialog(*offerToken, "cancel");
        ASSERT_TRUE(duplicate);
        EXPECT_FALSE(*duplicate);
        auto decision = controller->eval<Json>("return player.getProperty('zzdialogDecision')");
        ASSERT_TRUE(decision);
        EXPECT_EQ(*decision, Json("accept"));

        auto replace = [&](String const& templateId, String const& state,
                           bool portrait = false) -> std::expected<void, StarException> {
            auto stored = storedQuest("zzdialog-reused", templateId, state, portrait);
            if (!stored)
                return std::unexpected(std::move(stored.error()));
            auto loaded =
                domain->disk_load(JsonObject{{"quests", JsonObject{{"zzdialog-reused", *stored}}}});
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            return domain->init(**player, **world);
        };
        ASSERT_TRUE(replace("zzdialog-offer", "Offer"));
        ASSERT_TRUE(update());
        EXPECT_EQ(text("marker"), String("short"));
        // Native QuestPane centers the background bounds, ignoring parked controls.
        // Empty background art keeps this regression genuinely renderer-independent.
        EXPECT_EQ(pane->size(), Vec2I{});
        auto unusedMoney = pane->fetch_child<ImageWidget>("unusedMoney");
        ASSERT_TRUE(unusedMoney && *unusedMoney);
        EXPECT_EQ((*unusedMoney)->relative_position(), (Vec2I{60, 700}));
        auto stale = token();
        ASSERT_TRUE(stale);
        auto oldQuest = domain->get_quest("zzdialog-reused");
        ASSERT_TRUE(oldQuest);
        auto lockedStore = storedQuest("zzdialog-reused", "zzdialog-locked", "Offer", false);
        ASSERT_TRUE(lockedStore);
        auto locked = Quest::disk_load(root, *lockedStore);
        ASSERT_TRUE(locked);
        ASSERT_TRUE(domain->offer(*locked));
        ASSERT_TRUE(panes.dismiss_pane(pane));
        auto replacement = domain->get_quest("zzdialog-reused");
        ASSERT_TRUE(replacement);
        EXPECT_EQ((*replacement)->state(), QuestState::Offer);
        EXPECT_EQ((*oldQuest)->state(), QuestState::Offer);
        EXPECT_FALSE(domain->dialog_valid(*stale));
        ASSERT_TRUE(update());
        auto declineButton = pane->fetch_child<ButtonWidget>("btnDecline");
        ASSERT_TRUE(declineButton && *declineButton);
        EXPECT_EQ(pane->config().query("questDialog.canDecline"), Json(false));
        ASSERT_TRUE(pane->call("btnDecline"));
        ASSERT_TRUE(panes.dismiss_pane(pane));
        EXPECT_EQ((*replacement)->state(), QuestState::New);
        decision = controller->eval<Json>("return player.getProperty('zzdialogDecision')");
        ASSERT_TRUE(decision);
        EXPECT_EQ(*decision, Json("cancel"));
        ASSERT_TRUE(replace("zzdialog-custom", "Offer"));
        ASSERT_TRUE(update());
        EXPECT_EQ(text("marker"), String("custom"));
        ASSERT_TRUE(pane->call("btnDecline"));
        ASSERT_TRUE(panes.dismiss_pane(pane));
        decision = controller->eval<Json>("return player.getProperty('zzdialogDecision')");
        ASSERT_TRUE(decision);
        EXPECT_EQ(*decision, Json("decline"));
        // The same allocation returning to Offer is a new decision, not a revival
        // of an old response merely because its ID and current state match.
        ASSERT_TRUE(replace("zzdialog-offer", "Offer"));
        ASSERT_TRUE(update());
        auto priorOffer = token();
        ASSERT_TRUE(priorOffer);
        auto reoffered = domain->get_quest("zzdialog-reused");
        ASSERT_TRUE(reoffered);
        ASSERT_TRUE((*reoffered)->cancel_offer());
        ASSERT_TRUE((*reoffered)->offer());
        EXPECT_EQ((*reoffered)->state(), QuestState::Offer);
        EXPECT_FALSE(domain->dialog_valid(*priorOffer));
        ASSERT_TRUE(pane->call("btnAccept"));
        ASSERT_TRUE(panes.dismiss_pane(pane));
        EXPECT_EQ((*reoffered)->state(), QuestState::Offer);
        ASSERT_TRUE(update());
        auto renewedOffer = token();
        ASSERT_TRUE(renewedOffer);
        EXPECT_NE(*renewedOffer, *priorOffer);
        ASSERT_TRUE(pane->call("btnAccept"));
        ASSERT_TRUE(panes.dismiss_pane(pane));
        EXPECT_EQ((*reoffered)->state(), QuestState::Active);
        for (auto const& state : {String("Complete"), String("Failed")}) {
            ASSERT_TRUE(replace("zzdialog-custom", state));
            ASSERT_TRUE(update());
            EXPECT_EQ(text("marker"), String("custom"));
            EXPECT_EQ(text("lblQuestBody"),
                      state == "Complete" ? String("Completion body") : String("Failure body"));
            ASSERT_TRUE(panes.dismiss_pane(pane));
        }
        ASSERT_TRUE(replace("zzdialog-offer", "Offer"));
        ASSERT_TRUE(update());
        auto expired = domain->get_quest("zzdialog-reused");
        ASSERT_TRUE(expired);
        ASSERT_TRUE(controller->eval<LuaValue>(
            "manager:suspend({hasPlayer=true,inWorld=true,playerGeneration=1,worldGeneration=2})"));
        EXPECT_FALSE(pane);
        EXPECT_EQ((*expired)->state(), QuestState::New);
        ASSERT_TRUE(replace("zzdialog-complete", "Complete"));
        ASSERT_TRUE(update());
        auto escapedToken = token();
        ASSERT_TRUE(escapedToken);
        auto escaped = pane->send_event(KeyDownEvent{Key::Escape, KeyMod::NoMod});
        ASSERT_TRUE(escaped && *escaped);
        ASSERT_TRUE(panes.dismiss_pane(pane));
        EXPECT_FALSE(domain->dialog_valid(*escapedToken));
        EXPECT_EQ(cinemaLoads, 1);
        // Admin previews use the same real Lua layouts but cannot mutate a quest,
        // acknowledge a player's quest, or run its completion cinema.
        for (auto const& kind : {String("offer"), String("complete"), String("failed")}) {
            auto previewStore = storedQuest("zzdialog-preview", "zzdialog-custom", "Offer", false);
            ASSERT_TRUE(previewStore);
            auto preview = Quest::disk_load(root, *previewStore);
            ASSERT_TRUE(preview);
            ASSERT_TRUE(domain->preview_dialog(*preview, kind));
            ASSERT_TRUE(update());
            EXPECT_EQ(text("marker"), String("custom"));
            ASSERT_TRUE(pane->call("btnAccept"));
            ASSERT_TRUE(panes.dismiss_pane(pane));
            EXPECT_EQ((*preview)->state(), QuestState::Offer);
            EXPECT_EQ(cinemaLoads, 1);
        }
        EXPECT_FALSE(domain->pending_dialog("invalid"));
        EXPECT_FALSE(domain->finish_dialog(0, "invalid"));

        // Generic dismissal never executes cinema; explicit close propagates both
        // asset-fetch and native Cinematic::load failures without dismissing.
        ASSERT_TRUE(replace("zzdialog-missing", "Complete"));
        ASSERT_TRUE(update());
        auto missingToken = token();
        ASSERT_TRUE(missingToken);
        EXPECT_FALSE(domain->dialog_cinema(*missingToken));
        auto closeError = pane->evaluate("local ok = pcall(close); return ok");
        ASSERT_TRUE(closeError && *closeError);
        EXPECT_EQ(**closeError, Json(false));
        EXPECT_TRUE(pane->is_displayed());
        EXPECT_TRUE(domain->dialog_valid(*missingToken));
        ASSERT_TRUE(panes.dismiss_pane(pane));
        EXPECT_EQ(cinemaLoads, 1);
        ASSERT_TRUE(replace("zzdialog-malformed", "Complete"));
        ASSERT_TRUE(update());
        closeError = pane->evaluate("local ok = pcall(btnAccept); return ok");
        ASSERT_TRUE(closeError && *closeError);
        EXPECT_EQ(**closeError, Json(false));
        EXPECT_TRUE(pane->is_displayed());
        ASSERT_TRUE(panes.dismiss_pane(pane));
        EXPECT_EQ(cinemaLoads, 1);
        ASSERT_TRUE(replace("zzdialog-offer", "Offer"));
        auto errorView = domain->pending_dialog("offer");
        ASSERT_TRUE(errorView);
        auto errorToken = errorView->get<std::uint64_t>("token");
        ASSERT_TRUE(errorToken);
        ASSERT_TRUE(controller->eval<LuaValue>("player.setProperty('zzdialogThrow', true)"));
        // A failed quest hook is isolated; the dialog decision and cleanup complete.
        ASSERT_TRUE(controller->eval<LuaValue>(
            Star::format("player.finishQuestDialog({},'cancel')", *errorToken)));
        EXPECT_FALSE(domain->dialog_valid(*errorToken));
        ASSERT_TRUE(controller->eval<LuaValue>("player.setProperty('zzdialogThrow', false)"));
        ASSERT_TRUE(controller->eval<LuaValue>("manager:shutdown()"));
    });

}  // namespace
