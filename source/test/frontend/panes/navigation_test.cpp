#if defined(__linux__)
import std;
import star.main_interface_types;
import star.rpc_promise;
import star.test_universe;
import star.universe_client;
import star.warping;
import star.format;
import star.game_test;
import star.input_event;
import star.json;
import star.json_codec;
import star.key_bindings;
import star.list;
import star.rect;
import star.vector;
import star.set;
import star.string;
import star.root;
import star.content_runtime;
import star.configuration;
import star.gui_context;
import star.widget;
import star.stack_widget;
import star.button_widget;
import star.text_box_widget;
import star.lua;
import star.lua_converters;
import star.lua_game_converters;
import star.map;
import star.pane;
import star.pane_manager;
import star.registered_pane_manager;
import star.main_interface;
import star.assets;
import star.player_universe_map;
import star.uuid;
import star.game_types;
import star.file;
import star.random;
import star.algorithm;
import star.list_widget;
import star.player;
import star.player_lua_bindings;
import star.networked_animator;
import star.player_factory;
import star.player_storage;
import star.item;
import star.item_database;
import star.color;
import star.cinematic;
import star.world_server;
import star.casting;
import star.logging;
import star.camera_lua_bindings;
import star.world_camera;
import star.entity_rendering_types;
import star.json_extra;
import star.voice;
import star.renderer;
import star.mixer;
import star.ai_database;
import star.ai_interface;
import star.container_interface;
import star.container_object;
import star.fuel_widget;
import star.world_client;
import star.interaction_types;
import star.teleport_dialog;
import star.world_painter;
import star.item_bag;
import star.item_drop;
import star.item_grid_widget;
import star.object;
import star.object_database;
import star.item_descriptor;
import star.player_inventory;
import star.inventory_types;
import star.player_log;
import star.ai_types;
import star.application;
import star.application_controller;
import star.input;
import star.label_widget;
import star.ordered_set;
import star.player_types;
import star.gui_types;
import star.net_packets;
import star.wire_entity;
import star.wire_interface;
import star.wiring;
import star.world_geometry;
import star.frontend_test;
#include "gtest/gtest.h"

using namespace Star;
using namespace Star::frontend_test;

namespace {

void exercise_sail(GameTest& fixture, Application const& application) {
    TestDirectory directory(fixture.root().random());
    ASSERT_TRUE(directory);
    auto overlay = File::relative_to(*directory, "assets");
    ASSERT_TRUE(File::create_directory(overlay));
    String const formatted("^red;A\r\nB\x1breset;界\v.");
    auto writeMission = [&](String id, String text) -> std::expected<void, StarException> {
        Json speech = JsonObject{{"animation", "idle"}, {"text", std::move(text)}};
        Json language = JsonObject{{"buttonText", id},
                                   {"repeatButtonText", "Repeat"},
                                   {"selectSpeech", std::move(speech)}};
        Json value = JsonObject{{"missionName", id},
                                {"missionWorld", id},
                                {"icon", "/assetmissing.png"},
                                {"speciesText", JsonObject{{"default", std::move(language)}}}};
        auto encoded = value.print_json();
        if (!encoded)
            return std::unexpected(std::move(encoded.error()));
        return File::write_file(*encoded, File::relative_to(overlay, id + ".aimission"));
    };
    ASSERT_TRUE(writeMission("sail-reveal", formatted));
    ASSERT_TRUE(writeMission("sail-empty", ""));
    ASSERT_TRUE(File::write_file(
        String(
            R"([{"op":"add","path":"/companionsConfig","value":{"scripts":["/sailCrew.lua"]}}])"),
        File::relative_to(overlay, "player.config.patch")));
    ASSERT_TRUE(File::write_file(String(R"LUA(
    function init()
      message.setHandler("sailCrewPublish", function(_, isLocal, entries)
        assert(isLocal)
        playerCompanions.setCompanions("crew", entries)
        return playerCompanions.getCompanions("crew")
      end)
      message.setHandler("sailCrewDismissal", function()
        return storage.sailDismissal or { called = false }
      end)
    end

    function dismissCompanion(category, uuid)
      local kept = jarray()
      local removed = 0
      for _, recruit in ipairs(playerCompanions.getCompanions(category)) do
        if recruit.podUuid == uuid then
          removed = removed + 1
        else
          kept[#kept + 1] = recruit
        end
      end
      assert(removed == 1)
      playerCompanions.setCompanions(category, kept)
      storage.sailDismissal = { category = category, uuid = uuid }
    end
  )LUA"),
                                 File::relative_to(overlay, "sailCrew.lua")));
    auto createdRoot =
        create_private_overlay_root(fixture.root_settings(), *directory, overlay, "sail.config");
    ASSERT_TRUE(createdRoot) << createdRoot.error().what();
    auto& root = **createdRoot;
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration) << configuration.error().what();
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    auto input = Input::create(root);
    ASSERT_TRUE(input) << input.error().what();
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    ASSERT_TRUE(context) << context.error().what();
    (*context)->bind_input(**input);
    ASSERT_TRUE((*context)->render_init(application.renderer()));
    auto universe = TestUniverse::create(root, {800, 600});
    ASSERT_TRUE(universe) << universe.error().what();
    auto const& client = (*universe)->client();
    auto player = client->main_player();
    auto uuid = player->uuid();
    ASSERT_TRUE(uuid) << uuid.error().what();
    ASSERT_TRUE((*universe)->warp_player(ClientShipWorldId(*uuid)));
    ASSERT_TRUE(client->player_on_own_ship());
    auto& state = player->ai_state();
    state.availableMissions.clear();
    state.completedMissions.clear();
    state.availableMissions.add("sail-reveal");
    state.completedMissions.add("sail-empty");

    auto pane = AiInterface::create(**context, client);
    ASSERT_TRUE(pane) << pane.error().what();
    auto press = [&](String const& name) -> std::expected<void, StarException> {
        auto button = (*pane)->find_child<ButtonWidget>(name);
        if (!button)
            return std::unexpected(std::move(button.error()));
        auto pressed = (*button)->set_pressed(true);
        if (!pressed)
            return std::unexpected(std::move(pressed.error()));
        return (*button)->set_pressed(false);
    };
    auto missions = (*pane)->find_child<ListWidget>("missionItemList");
    auto text = (*pane)->find_child<LabelWidget>("missionText");
    auto status = (*pane)->find_child<LabelWidget>("shipStatusText");
    ASSERT_TRUE(missions && text && status);
    ASSERT_TRUE((*pane)->displayed());
    EXPECT_EQ((*status)->get_text_char_limit(), 0u);
    ASSERT_TRUE(press("showMissions"));  // No update between initial display and navigation.
    ASSERT_EQ((*missions)->list_size(), 2u);
    auto row = (*missions)->item_at(0);
    auto repeat = (*missions)->item_at(1)->fetch_child<LabelWidget>("itemName");
    ASSERT_TRUE(repeat);
    EXPECT_EQ((*repeat)->text(), "Repeat");
    ASSERT_TRUE((*missions)->set_selected(0));
    EXPECT_EQ((*text)->text(), formatted);
    EXPECT_EQ((*text)->get_text_char_limit(), 0u);
    auto database = root.content().get<AiDatabase>();
    ASSERT_TRUE(database) << database.error().what();
    float rate = (*database)->characters_per_second();
    ASSERT_GT(rate, 0.0f);
    // Both label setters replace the measured size. A custom size surviving a
    // tick proves neither setter ran when the integer reveal count stayed put.
    Vec2I const customSize{123, 45};
    (*text)->set_size(customSize);
    ASSERT_TRUE((*pane)->update(0.25f / rate));
    EXPECT_EQ((*text)->get_text_char_limit(), 0u);
    EXPECT_EQ((*text)->size(), customSize);
    ASSERT_TRUE((*pane)->update(1.25f / rate));
    EXPECT_EQ((*text)->get_text_char_limit(), 1u);
    EXPECT_NE((*text)->size(), customSize);
    ASSERT_TRUE((*pane)->update(4.0f / rate));
    EXPECT_EQ((*text)->get_text_char_limit(), 4u);
    (*text)->set_size(customSize);
    ASSERT_TRUE((*pane)->update(0.0f));
    EXPECT_EQ((*text)->get_text_char_limit(), 4u);
    EXPECT_EQ((*text)->size(), customSize);
    ASSERT_TRUE(press("backButton"));
    EXPECT_EQ((*missions)->item_at(0), row);  // Navigation must not rebuild unchanged rows.
    ASSERT_TRUE((*missions)->set_selected(1));
    EXPECT_TRUE((*text)->text().empty());
    EXPECT_EQ((*text)->get_text_char_limit(), 0u);
    ASSERT_TRUE((*pane)->update(1.0f / rate));
    EXPECT_EQ((*text)->get_text_char_limit(), 0u);

    ASSERT_TRUE(press("backButton"));
    ASSERT_TRUE(press("backButton"));
    state.availableMissions.add("missing-sail-regression-mission");
    ASSERT_TRUE(press("showCrew"));  // An unrelated missing mission must not block the crew page.
    ASSERT_TRUE((*pane)->update(0.0f));
    EXPECT_EQ((*missions)->item_at(0), row);
    auto crew = (*pane)->find_child<ListWidget>("crewItemList");
    auto crewStack = (*pane)->find_child<StackWidget>("crewStack");
    auto recruitName = (*pane)->find_child<LabelWidget>("recruitName");
    auto recruitText = (*pane)->find_child<LabelWidget>("recruitText");
    ASSERT_TRUE(crew && crewStack && recruitName && recruitText);
    auto emptyCrewPage = (*crewStack)->get_child_num(0);
    auto crewListPage = (*crewStack)->get_child_num(1);
    auto recruitPage = (*crewStack)->get_child_num(2);
    ASSERT_TRUE(emptyCrewPage && crewListPage && recruitPage);
    EXPECT_TRUE((*emptyCrewPage)->visibility());

    auto crewMessage = [&](String const& name, JsonArray const& args = {}) {
        return client->world_client()
            ->send_entity_message(player->entity_id(), name, args)
            .and_then([](RpcPromise<Json> const& promise) { return promise.result(); });
    };
    auto publishCrew = [&](JsonArray const& recruits) {
        Json expected(recruits);
        auto published = crewMessage("sailCrewPublish", {expected});
        if (!published)
            ADD_FAILURE() << published.error().what();
        return published && *published && **published == expected;
    };
    String const podUuid("1234567890abcdef1234567890abcdef");
    Json const first = JsonObject{{"name", "First"},
                                  {"description", "The first recruit"},
                                  {"podUuid", podUuid},
                                  {"unknownField", "preserved"}};
    Json const second =
        JsonObject{{"name", "Second"}, {"podUuid", "fedcba0987654321fedcba0987654321"}};
    ASSERT_TRUE(publishCrew({first, second}));
    ASSERT_TRUE((*pane)->update(0.0f));
    ASSERT_TRUE((*crewListPage)->visibility());
    ASSERT_EQ((*crew)->list_size(), 2u);
    auto firstRow = (*crew)->item_at(0);
    ASSERT_TRUE(publishCrew({first, second}));
    ASSERT_TRUE((*pane)->update(0.0f));
    EXPECT_EQ((*crew)->item_at(0), firstRow);

    ASSERT_TRUE((*crew)->set_selected(0));
    ASSERT_TRUE((*recruitPage)->visibility());
    EXPECT_EQ((*recruitName)->text(), "First");
    EXPECT_EQ((*recruitText)->text(), "The first recruit");
    ASSERT_TRUE((*pane)->update(2.0f / rate));
    auto revealLimit = (*recruitText)->get_text_char_limit();
    ASSERT_GT(revealLimit, 0u);
    for (int publication = 0; publication < 2; ++publication) {
        ASSERT_TRUE(publishCrew({first, second}));
        ASSERT_TRUE((*pane)->update(0.0f));
        EXPECT_TRUE((*recruitPage)->visibility());
        EXPECT_EQ((*recruitText)->get_text_char_limit(), revealLimit);
    }
    ASSERT_TRUE(publishCrew({second, first}));
    ASSERT_TRUE((*pane)->update(0.0f));
    EXPECT_TRUE((*recruitPage)->visibility());
    EXPECT_EQ((*recruitName)->text(), "First");
    ASSERT_TRUE(press("backButton"));
    ASSERT_TRUE((*crewListPage)->visibility());
    ASSERT_TRUE((*crew)->set_selected(1));
    EXPECT_EQ((*recruitName)->text(), "First");

    Json const renamed =
        JsonObject{{"name", "Renamed"}, {"description", "The first recruit"}, {"podUuid", podUuid}};
    ASSERT_TRUE(publishCrew({second, renamed}));
    ASSERT_TRUE((*pane)->update(0.0f));
    ASSERT_TRUE((*crewListPage)->visibility());
    EXPECT_FALSE((*recruitPage)->visibility());
    auto renamedLabel = (*crew)->item_at(1)->fetch_child<LabelWidget>("itemName");
    ASSERT_TRUE(renamedLabel);
    EXPECT_EQ((*renamedLabel)->text(), "Renamed");
    ASSERT_TRUE((*crew)->set_selected(1));
    EXPECT_EQ((*recruitName)->text(), "Renamed");
    ASSERT_TRUE(publishCrew({second}));
    ASSERT_TRUE((*pane)->update(0.0f));
    EXPECT_TRUE((*crewListPage)->visibility());
    EXPECT_FALSE((*recruitPage)->visibility());
    EXPECT_EQ((*crew)->list_size(), 1u);

    ASSERT_TRUE(publishCrew({first}));
    ASSERT_TRUE(
        (*crew)->set_selected(0));  // The displayed row is stale; do not open the wrong recruit.
    ASSERT_TRUE((*crewListPage)->visibility());
    ASSERT_EQ((*crew)->list_size(), 1u);
    auto refreshedLabel = (*crew)->item_at(0)->fetch_child<LabelWidget>("itemName");
    ASSERT_TRUE(refreshedLabel);
    EXPECT_EQ((*refreshedLabel)->text(), "First");

    ASSERT_TRUE(publishCrew({second, JsonObject{{"name", false}}}));
    EXPECT_FALSE((*pane)->update(0.0f));
    EXPECT_FALSE((*pane)->update(0.0f));
    ASSERT_TRUE(publishCrew({first}));
    ASSERT_TRUE((*pane)->update(0.0f));
    EXPECT_EQ((*crew)->list_size(), 1u);
    ASSERT_TRUE(publishCrew({JsonObject{{"name", "Bad description"}, {"description", false}}}));
    ASSERT_TRUE((*pane)->update(0.0f));
    EXPECT_FALSE((*crew)->set_selected(0));
    EXPECT_TRUE((*crewListPage)->visibility());
    EXPECT_FALSE((*pane)->update(0.0f));

    ASSERT_TRUE(publishCrew({JsonObject{{"name", "First"}, {"podUuid", "not-a-uuid"}}}));
    ASSERT_TRUE((*pane)->update(0.0f));
    ASSERT_TRUE((*crew)->set_selected(0));
    EXPECT_TRUE((*recruitPage)->visibility());
    EXPECT_FALSE(press("dismissRecruit"));  // A malformed UUID is not needed until dismissal.
    EXPECT_TRUE((*recruitPage)->visibility());
    auto beforeDismissal = crewMessage("sailCrewDismissal");
    ASSERT_TRUE(beforeDismissal && *beforeDismissal);
    EXPECT_EQ(**beforeDismissal, (JsonObject{{"called", false}}));

    ASSERT_TRUE(publishCrew({first}));
    ASSERT_TRUE((*pane)->update(0.0f));
    ASSERT_TRUE((*crewListPage)->visibility());
    ASSERT_TRUE((*crew)->set_selected(0));
    ASSERT_TRUE((*recruitPage)->visibility());
    ASSERT_TRUE(press("dismissRecruit"));
    auto dismissed = crewMessage("sailCrewDismissal");
    ASSERT_TRUE(dismissed && *dismissed);
    EXPECT_EQ(**dismissed, (JsonObject{{"category", "crew"}, {"uuid", podUuid}}));
    EXPECT_TRUE((*emptyCrewPage)->visibility());
    EXPECT_EQ((*crew)->list_size(), 0u);

    ASSERT_TRUE(press("backButton"));
    EXPECT_FALSE(press("showMissions"));  // The same mission error belongs on its own page.
    state.availableMissions.clear();
    state.completedMissions.clear();
    ASSERT_TRUE(press("showMissions"));
    EXPECT_EQ((*missions)->list_size(), 0u);
    auto empty = (*pane)->find_child<LabelWidget>("noMissionsText");
    ASSERT_TRUE(empty);
    EXPECT_EQ((*empty)->get_text_char_limit(), 0u);
    ASSERT_TRUE((*pane)->dismissed());
    ASSERT_TRUE((*universe)->close());
}

const GameTestRegistration SAIL_NAVIGATION("AiInterface", "PageSnapshotsAndSpeechReveal",
                                           [](GameTest& fixture) {
                                               run_surface_scenario(fixture, exercise_sail);
                                           });

void exercise_teleport_replacement(GameTest& fixture, Application const& application) {
    auto& root = fixture.root();
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration);
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    // frontend_tests does not use ClientApplication's window defaults. The
    // real MainInterface constructs its graphics menu before any interaction.
    ASSERT_TRUE((*configuration)->set("fullscreenResolution", JsonArray{800, 600}));
    ASSERT_TRUE((*configuration)->set("fullscreen", false));
    ASSERT_TRUE((*configuration)->set("borderless", false));
    ASSERT_TRUE((*configuration)->set("speechBubbles", true));
    ASSERT_TRUE((*configuration)->set("interactiveHighlight", true));
    ASSERT_TRUE((*configuration)->set("monochromeLighting", false));
    auto input = Input::create(root);
    auto voice = Voice::create(root, application.app_controller());
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    ASSERT_TRUE(input && voice && context);
    (*context)->bind_input(**input);
    (*context)->bind_voice(**voice);
    ASSERT_TRUE((*context)->render_init(application.renderer()));
    auto painter = WorldPainter::create(root);
    ASSERT_TRUE(painter) << painter.error().what();
    (*painter)->camera().set_screen_size(application.renderer()->screen_size());
    auto universe = TestUniverse::create(root, {800, 600});
    ASSERT_TRUE(universe) << universe.error().what();
    auto client = (*universe)->client();
    auto player = client->main_player();
    player->log().set_intro_complete(true);
    ASSERT_TRUE((*universe)->warp_player(InstanceWorldId("outpost")));
    auto allowed = client->can_teleport();
    ASSERT_TRUE(allowed) << allowed.error().what();
    ASSERT_TRUE(*allowed);
    auto camera = lua_bindings::make_camera_callbacks(root, (*painter)->camera());
    ASSERT_TRUE(camera) << camera.error().what();
    ASSERT_TRUE(client->set_lua_callbacks("camera", *camera));
    auto cinema = Cinematic::create(**context);
    ASSERT_TRUE(cinema) << cinema.error().what();
    auto interface = MainInterface::create(**context, client, *painter, *cinema);
    ASSERT_TRUE(interface) << interface.error().what();
    auto open = [&](Json data) {
        return InteractAction(InteractActionType::OpenTeleportDialog, player->entity_id(),
                              std::move(data));
    };
    Json destination = JsonObject{{"warpAction", "OwnShip"}, {"name", "Ship"}};
    Json valid = JsonObject{{"destinations", JsonArray{destination}}};
    auto displayed = (*interface)->handle_interact_action(open(valid));
    ASSERT_TRUE(displayed) << displayed.error().what();
    auto& manager = (*interface)->pane_manager();
    auto previous = as<TeleportDialog>(manager.top_pane({PaneLayer::ModalWindow}));
    ASSERT_TRUE(previous);
    auto expectDestinations = [](TeleportDialog& dialog, std::initializer_list<String> names) {
        auto list = dialog.require_child<ListWidget>("bookmarkList.bookmarkItemList");
        ASSERT_TRUE(list) << list.error().what();
        ASSERT_EQ((*list)->list_size(), names.size());
        std::size_t index{};
        for (auto const& name : names) {
            auto label = (*list)->item_at(index++)->require_child<LabelWidget>("name");
            ASSERT_TRUE(label) << label.error().what();
            EXPECT_EQ((*label)->text(), name);
        }
    };
    expectDestinations(*previous, {"Ship"});
    auto saved = player->universe_map()->to_json();
    ASSERT_TRUE(saved);
    auto world = client->player_world();
    // Validate even a filtered-out row, before a bookmark editor or replacement
    // pane can take ownership. Deliver a valid request from the same player batch.
    Json bad = JsonObject{{"canBookmark", true},
                          {"destinations",
                           JsonArray{destination, JsonObject{{"prerequisiteQuest", "uncompleted"},
                                                             {"warpAction", "OwnShip"},
                                                             {"name", JsonArray{}}}}}};
    ASSERT_TRUE(player->interact(open(std::move(bad))));
    Json replacement = JsonObject{
        {"destinations",
         JsonArray{JsonObject{{"warpAction", "Return"}, {"name", "Return trip"}},
                   JsonObject{{"warpAction", "InstanceWorld:outpost=123"}, {"name", "Outpost"}}}}};
    ASSERT_TRUE(player->interact(open(std::move(replacement))));
    auto actions = player->pull_interact_actions();
    ASSERT_TRUE(actions);
    ASSERT_EQ(actions->size(), 2u);
    ASSERT_TRUE((*interface)->handle_interact_action(std::move((*actions)[0])));
    EXPECT_EQ(manager.top_pane({PaneLayer::ModalWindow}), previous);
    EXPECT_FALSE(previous->is_dismissed());
    expectDestinations(*previous, {"Ship"});
    ASSERT_TRUE((*interface)->handle_interact_action(std::move((*actions)[1])));
    auto next = as<TeleportDialog>(manager.top_pane({PaneLayer::ModalWindow}));
    ASSERT_TRUE(next);
    EXPECT_NE(previous, next);
    EXPECT_TRUE(previous->is_dismissed());
    EXPECT_FALSE(next->is_dismissed());
    expectDestinations(*next, {"Return trip", "Outpost"});
    auto after = player->universe_map()->to_json();
    ASSERT_TRUE(after);
    EXPECT_EQ(*after, *saved);
    EXPECT_EQ(client->player_world(), world);
    EXPECT_FALSE(player->is_teleporting());
    interface->reset();
    ASSERT_TRUE((*universe)->close());
}

const GameTestRegistration TELEPORT_REPLACEMENT(
    "TeleportDialog", "RejectedRequestKeepsOldPaneAndNextActionOpens",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_teleport_replacement); });

constexpr WireNode WIRE_IN{WireDirection::Input, 0};
constexpr WireNode WIRE_OUT{WireDirection::Output, 0};

struct WireStripe {
    Vec2F begin;
    Vec2F end;
    Vec4B color;
};

class WireSurface {
public:
    explicit WireSurface(Renderer& renderer) : renderer(renderer) {}

    ~WireSurface() {
        pane.reset();
        if (world)
            EXPECT_TRUE(world->close());
        world.reset();
        universe_.reset();
        painter_.reset();
        context_.reset();
        input_.reset();
        root_.reset();
        if (!directory_.empty())
            EXPECT_TRUE(File::remove_all(directory_));
    }

    static std::expected<std::unique_ptr<WireSurface>, StarException>
    create(GameTest& fixture, Application const& application) {
        auto surface = std::make_unique<WireSurface>(*application.renderer());
        auto directory = File::temporary_directory(fixture.root().random());
        if (!directory)
            return std::unexpected(std::move(directory.error()));
        surface->directory_ = std::move(*directory);
        auto overlay = File::relative_to(surface->directory_, "assets");
        if (auto created = File::create_directory(overlay); !created)
            return std::unexpected(std::move(created.error()));
        if (auto written = File::write_file(String(R"({
                "objectName":"wire-surface-object", "hasObjectItem":false,
                "clientEntityMode":"ClientMasterAllowed",
                "orientations":[{"imageLayers":[], "spaces":[[0,0]], "anchors":[]}]
            })"),
                                            File::relative_to(overlay, "wire-surface.object"));
            !written)
            return std::unexpected(std::move(written.error()));
        auto root = create_private_overlay_root(fixture.root_settings(), surface->directory_,
                                                overlay, "wire-surface.config");
        if (!root)
            return std::unexpected(std::move(root.error()));
        surface->root_ = std::move(*root);
        auto& game = *surface->root_;
        auto config = game.configuration();
        if (!config)
            return std::unexpected(std::move(config.error()));
        if (auto configured = (*config)->set("bindings", JsonObject{}); !configured)
            return std::unexpected(std::move(configured.error()));
        auto input = Input::create(game);
        if (!input)
            return std::unexpected(std::move(input.error()));
        surface->input_ = std::move(*input);
        auto context = make_creation_context(game, application, *surface->input_);
        if (!context)
            return std::unexpected(std::move(context.error()));
        surface->context_ = std::move(*context);
        auto universe =
            UniverseClient::create(game, {}, {}, File::relative_to(surface->directory_, "client"));
        if (!universe)
            return std::unexpected(std::move(universe.error()));
        surface->universe_ = std::move(*universe);

        // The blank server supplies the real WorldStart. Do not tick it: the
        // surface intentionally displays stale wire records before reconciliation.
        auto storage = File::ephemeral_file(game.random());
        if (!storage)
            return std::unexpected(std::move(storage.error()));
        auto server = WorldServer::create(game, {512, 512}, std::move(*storage));
        if (!server)
            return std::unexpected(std::move(server.error()));
        auto closeServer = make_scope_exit([&] { EXPECT_TRUE((*server)->close()); });
        auto client = WorldClient::create(game, MAIN_CLIENT_WORLD_ID, *surface->universe_);
        if (!client)
            return std::unexpected(std::move(client.error()));
        surface->world = std::move(*client);
        auto accepted = (*server)->add_client(MIN_CLIENT_CONNECTION_ID,
                                              SpawnTargetPosition(Vec2F(surface->origin)), true);
        if (!accepted)
            return std::unexpected(std::move(accepted.error()));
        if (!*accepted)
            return std::unexpected(StarException("Wire surface client did not join the world"));
        auto start = (*server)->get_outgoing_packets(MIN_CLIENT_CONNECTION_ID);
        if (!start)
            return std::unexpected(std::move(start.error()));
        if (auto started = surface->world->handle_incoming_packets(*start); !started)
            return std::unexpected(std::move(started.error()));
        if (auto acknowledged =
                (*server)->handle_incoming_packets(MIN_CLIENT_CONNECTION_ID,
                                                   surface->world->get_outgoing_packets());
            !acknowledged)
            return std::unexpected(std::move(acknowledged.error()));

        auto players = game.content().get<PlayerFactory>();
        if (!players)
            return std::unexpected(std::move(players.error()));
        auto player = (*players)->create();
        if (!player)
            return std::unexpected(std::move(player.error()));
        auto painter = WorldPainter::create(game);
        if (!painter)
            return std::unexpected(std::move(painter.error()));
        surface->painter_ = std::move(*painter);
        surface->painter_->camera().set_world_geometry(surface->world->geometry());
        surface->painter_->camera().set_screen_size(surface->renderer.screen_size());
        auto pane =
            WirePane::create(*surface->context_, surface->world, *player, surface->painter_);
        if (!pane)
            return std::unexpected(std::move(pane.error()));
        surface->pane = std::move(*pane);
        if (auto displayed = surface->pane->displayed(); !displayed)
            return std::unexpected(std::move(displayed.error()));
        surface->show({-20, -12, 20, 12});
        return surface;
    }

    std::expected<std::shared_ptr<Object>, StarException>
    add_object(Vec2I offset, std::optional<Vec2I> input = Vec2I{0, 1},
               std::optional<Vec2I> output = Vec2I{0, 0}) {
        auto objects = root_->content().get<ObjectDatabase>();
        if (!objects)
            return std::unexpected(std::move(objects.error()));
        // Load the same orientation even on an occupied tile, just as stored
        // objects can overlap. Keep the actual Object node/state implementation.
        auto object = (*objects)->disk_load_object(
            JsonObject{{"name", "wire-surface-object"},
                       {"tilePosition", json_from_vec2i(origin + offset)},
                       {"orientationIndex", 0},
                       {"direction", "left"},
                       {"parameters",
                        JsonObject{{"inputNodes",
                                    input ? JsonArray{json_from_vec2i(*input)} : JsonArray{}},
                                   {"outputNodes",
                                    output ? JsonArray{json_from_vec2i(*output)} : JsonArray{}},
                                   {"inputNodesConfig",
                                    JsonArray{JsonObject{{"color", JsonArray{0, 0, 255}}}}},
                                   {"outputNodesConfig",
                                    JsonArray{JsonObject{{"color", JsonArray{0, 255, 0}}}}}}},
                       {"inputWireNodes", JsonArray{}},
                       {"outputWireNodes",
                        JsonArray{JsonObject{{"connections", JsonArray{}}, {"state", true}}}}});
        if (!object)
            return std::unexpected(std::move(object.error()));
        if (auto added = world->add_entity(*object); !added)
            return std::unexpected(std::move(added.error()));
        return object;
    }

    void show(RectI offsets) {
        auto& camera = painter_->camera();
        camera.set_pixel_ratio(static_cast<float>(renderer.screen_size()[0]) /
                               (TILE_PIXELS * offsets.width()));
        camera.set_center_world_position(Vec2F(origin) + RectF(offsets).center(), true);
        world->set_client_window(offsets.translated(origin));
    }

    Vec2F screen(Vec2I offset) const {
        return painter_->camera().world_to_screen(center_of_tile(origin + offset));
    }

    std::expected<WireConnector::SwingResult, StarException> swing_at(Vec2F worldPosition,
                                                                      FireMode mode) {
        auto const button = mode == FireMode::Primary ? MouseButton::Left : MouseButton::Right;
        auto event = pane->send_event(
            MouseButtonDownEvent{button, painter_->camera().world_to_screen(worldPosition)});
        if (!event)
            return std::unexpected(std::move(event.error()));
        return pane->swing(world->geometry(), worldPosition, mode);
    }

    std::expected<std::vector<WireStripe>, StarException> capture_wires() {
        if (auto flushed = renderer.flush(); !flushed)
            return std::unexpected(std::move(flushed.error()));
        auto size = context_->window_interface_size();
        if (!size)
            return std::unexpected(std::move(size.error()));
        if (auto rendered = pane->render(RectI(Vec2I{}, Vec2I(*size))); !rendered)
            return std::unexpected(std::move(rendered.error()));
        std::vector<WireStripe> stripes;
        for (auto const& primitive : renderer.immediate_primitives()) {
            // Node icons are textured. Each beam stripe is a flat screen quad;
            // the midpoints of its short sides recover the wire's endpoints.
            if (auto quad = std::get_if<RenderQuad>(&primitive); quad && !quad->texture)
                stripes.push_back({(quad->a.screenCoordinate + quad->b.screenCoordinate) / 2,
                                   (quad->c.screenCoordinate + quad->d.screenCoordinate) / 2,
                                   quad->a.color});
        }
        if (auto flushed = renderer.flush(); !flushed)
            return std::unexpected(std::move(flushed.error()));
        return stripes;
    }

    Renderer& renderer;
    Vec2I const origin{256, 256};
    std::shared_ptr<WorldClient> world;
    std::shared_ptr<WirePane> pane;
private:
    String directory_;
    std::unique_ptr<Root> root_;
    std::shared_ptr<Input> input_;
    std::shared_ptr<GuiContext> context_;
    std::shared_ptr<UniverseClient> universe_;
    std::shared_ptr<WorldPainter> painter_;
};

std::expected<void, StarException> connect_wire_objects(Object& output, Object& input) {
    if (auto connected = output.add_node_connection(WIRE_OUT, {input.tile_position(), 0});
        !connected)
        return connected;
    return input.add_node_connection(WIRE_IN, {output.tile_position(), 0});
}

bool matches_wire(WireStripe const& stripe, Vec2F first, Vec2F second) {
    auto samePoint = [](Vec2F a, Vec2F b) { return (a - b).magnitude_squared() < 0.0001f; };
    return (samePoint(stripe.begin, first) && samePoint(stripe.end, second)) ||
           (samePoint(stripe.begin, second) && samePoint(stripe.end, first));
}

void exercise_wire_direction(GameTest& fixture, Application const& application) {
    auto created = WireSurface::create(fixture, application);
    ASSERT_TRUE(created) << created.error().what();
    auto& surface = **created;
    ASSERT_TRUE(surface.add_object({-8, 0}));
    ASSERT_TRUE(surface.add_object({8, 0}));
    // Use the world's actual traversal order, not an assumption about the
    // spatial index. Reverse only the edge to exercise both visit orders.
    auto visible = surface.world->query<WireEntity>(RectF(surface.world->client_window()));
    ASSERT_TRUE(visible) << visible.error().what();
    ASSERT_EQ(visible->size(), 2u);
    auto first = as<Object>((*visible)[0]);
    auto second = as<Object>((*visible)[1]);
    ASSERT_TRUE(first && second);
    auto countStripes = [&](std::vector<WireStripe> const& stripes, Object const& output,
                            Object const& input) {
        auto begin = surface.screen(output.tile_position() - surface.origin);
        auto end = surface.screen(input.tile_position() - surface.origin + Vec2I{0, 1});
        return std::ranges::count_if(stripes, [&](auto const& stripe) {
            return matches_wire(stripe, begin, end);
        });
    };
    ASSERT_TRUE(connect_wire_objects(*first, *second));
    auto outputFirst = surface.capture_wires();
    ASSERT_TRUE(outputFirst) << outputFirst.error().what();
    EXPECT_EQ(outputFirst->size(), 3u);
    EXPECT_EQ(countStripes(*outputFirst, *first, *second), 3);

    ASSERT_TRUE(first->remove_node_connection(WIRE_OUT, {second->tile_position(), 0}));
    ASSERT_TRUE(second->remove_node_connection(WIRE_IN, {first->tile_position(), 0}));
    ASSERT_TRUE(connect_wire_objects(*second, *first));
    auto inputFirst = surface.capture_wires();
    ASSERT_TRUE(inputFirst) << inputFirst.error().what();
    EXPECT_EQ(inputFirst->size(), 3u);
    EXPECT_EQ(countStripes(*inputFirst, *second, *first), 3);

    // Same pair of anchors and node indices, opposite directed edge.
    ASSERT_TRUE(connect_wire_objects(*first, *second));
    auto reciprocal = surface.capture_wires();
    ASSERT_TRUE(reciprocal) << reciprocal.error().what();
    EXPECT_EQ(reciprocal->size(), 6u);
    EXPECT_EQ(countStripes(*reciprocal, *first, *second), 3);
    EXPECT_EQ(countStripes(*reciprocal, *second, *first), 3);
}

void exercise_wire_offscreen(GameTest& fixture, Application const& application) {
    auto created = WireSurface::create(fixture, application);
    ASSERT_TRUE(created) << created.error().what();
    auto& surface = **created;
    auto output = surface.add_object({0, 0});
    auto bad = surface.add_object({24, -3});
    auto good = surface.add_object({24, 4}, Vec2I{0, 2});
    ASSERT_TRUE(output && bad && good);
    auto visible = surface.world->query<WireEntity>(RectF(surface.world->client_window()));
    ASSERT_TRUE(visible) << visible.error().what();
    ASSERT_EQ(visible->size(), 1u);
    ASSERT_EQ(visible->front()->entity_id(), (*output)->entity_id());
    ASSERT_GT(surface.screen({24, 6})[0], surface.renderer.screen_size()[0]);

    // The first record targets a real object with a bad node index. The very
    // next record on the same output must use its own valid source color.
    ASSERT_TRUE((*output)->add_node_connection(WIRE_OUT, {(*bad)->tile_position(), 9}));
    ASSERT_TRUE(connect_wire_objects(**output, **good));
    auto stripes = surface.capture_wires();
    ASSERT_TRUE(stripes) << stripes.error().what();
    ASSERT_EQ(stripes->size(), 6u);
    for (std::size_t i = 0; i != 3; ++i) {
        EXPECT_TRUE(matches_wire((*stripes)[i], surface.screen({0, 0}), surface.screen({24, -3})));
        EXPECT_TRUE(
            matches_wire((*stripes)[3 + i], surface.screen({0, 0}), surface.screen({24, 6})));
    }
    EXPECT_GT((*stripes)[0].color[0], 0);
    EXPECT_EQ((*stripes)[0].color[1], 0);
    EXPECT_EQ((*stripes)[0].color[2], 0);
    EXPECT_EQ((*stripes)[3].color[0], 0);
    EXPECT_EQ((*stripes)[3].color[1], 255);
    EXPECT_EQ((*stripes)[3].color[2], 0);
}

void exercise_wire_overlap(GameTest& fixture, Application const& application) {
    auto created = WireSurface::create(fixture, application);
    ASSERT_TRUE(created) << created.error().what();
    auto& surface = **created;
    Vec2I inputOffset{0, 2};
    Vec2I outputOffset{2, 0};
    auto input = surface.add_object({}, inputOffset, std::nullopt);
    auto output = surface.add_object({}, std::nullopt, outputOffset);
    ASSERT_TRUE(input && output);
    auto overlapping = surface.world->at_tile<WireEntity>(surface.origin);
    ASSERT_TRUE(overlapping) << overlapping.error().what();
    ASSERT_EQ(overlapping->size(), 2u);
    // Whichever entity the tile lookup returns second supplies the selected
    // node, so update and render must both skip the same first candidate.
    auto inputSecond = overlapping->back()->entity_id() == (*input)->entity_id();
    auto direction = inputSecond ? WireDirection::Input : WireDirection::Output;
    auto offset = inputSecond ? inputOffset : outputOffset;
    ASSERT_EQ(overlapping->front()->node_count(direction), 0u);
    ASSERT_EQ(overlapping->back()->node_count(direction), 1u);

    ASSERT_EQ(surface.swing_at(center_of_tile(surface.origin + offset), FireMode::Primary),
              WireConnector::Connect);
    auto scale = surface.pane->context().interface_scale();
    Vec2F cursor = Vec2F{120, 80} * scale;
    ASSERT_TRUE(surface.pane->send_event(MouseMoveEvent{{}, cursor}));
    ASSERT_TRUE(surface.pane->update(0));
    ASSERT_TRUE(surface.pane->connecting());
    auto preview = surface.capture_wires();
    ASSERT_TRUE(preview) << preview.error().what();
    ASSERT_EQ(preview->size(), 3u);
    for (auto const& stripe : *preview)
        EXPECT_TRUE(matches_wire(stripe, surface.screen(offset), cursor));

    ASSERT_TRUE(surface.world->remove_entity(overlapping->back()->entity_id(), false));
    ASSERT_TRUE(surface.pane->update(0));
    EXPECT_FALSE(surface.pane->connecting());
    auto canceled = surface.capture_wires();
    ASSERT_TRUE(canceled) << canceled.error().what();
    EXPECT_TRUE(canceled->empty());
}

void exercise_wire_chaining(GameTest& fixture, Application const& application) {
    auto created = WireSurface::create(fixture, application);
    ASSERT_TRUE(created) << created.error().what();
    auto& surface = **created;
    auto output = surface.add_object({0, 0});
    auto left = surface.add_object({-6, 0});
    auto right = surface.add_object({6, 0});
    ASSERT_TRUE(output && left && right);
    surface.world->get_outgoing_packets();  // Drain local object creation, not swing results.
    auto swing = [&](Vec2I offset, FireMode mode = FireMode::Primary) {
        return surface.swing_at(center_of_tile(surface.origin + offset), mode);
    };
    ASSERT_EQ(swing({0, 0}), WireConnector::Connect);
    EXPECT_EQ(swing({0, 1}), WireConnector::Mismatch);   // Same entity, opposite direction.
    EXPECT_EQ(swing({-6, 0}), WireConnector::Mismatch);  // Different entity, same direction.
    EXPECT_TRUE(surface.pane->connecting());
    ASSERT_EQ(swing({-6, 1}), WireConnector::Connect);
    ASSERT_TRUE(surface.pane->update(0));
    ASSERT_TRUE(surface.pane->connecting());
    ASSERT_EQ(swing({6, 1}), WireConnector::Connect);
    ASSERT_TRUE(surface.pane->connecting());
    auto packets = surface.world->get_outgoing_packets();
    ASSERT_EQ(packets.size(), 2u);
    std::array<Vec2I, 2> destinations{(*left)->tile_position(), (*right)->tile_position()};
    for (std::size_t i = 0; i != destinations.size(); ++i) {
        auto packet = as<ConnectWirePacket>(packets[i]);
        ASSERT_TRUE(packet);
        EXPECT_EQ(packet->outputConnection, (WireConnection{(*output)->tile_position(), 0}));
        EXPECT_EQ(packet->inputConnection, (WireConnection{destinations[i], 0}));
    }

    ASSERT_TRUE(connect_wire_objects(**output, **left));
    ASSERT_TRUE(connect_wire_objects(**output, **right));
    // A right-click in the overlap of the two hit boxes is nearer the
    // unconnected input, but must disconnect the connected output.
    auto alternative = surface.swing_at(Vec2F(surface.origin) + Vec2F{0.5f, 1.25f}, FireMode::Alt);
    ASSERT_EQ(alternative, WireConnector::Connect);
    EXPECT_FALSE(surface.pane->connecting());
    packets = surface.world->get_outgoing_packets();
    ASSERT_EQ(packets.size(), 1u);
    auto disconnect = as<DisconnectAllWiresPacket>(packets.front());
    ASSERT_TRUE(disconnect);
    EXPECT_EQ(disconnect->entityPosition, (*output)->tile_position());
    EXPECT_EQ(disconnect->wireNode.direction, WireDirection::Output);
    EXPECT_EQ(disconnect->wireNode.nodeIndex, 0u);

    ASSERT_EQ(swing({0, 0}), WireConnector::Connect);
    ASSERT_EQ(swing({0, 6}, FireMode::Alt), WireConnector::Nothing);
    EXPECT_FALSE(surface.pane->connecting());
    EXPECT_TRUE(surface.world->get_outgoing_packets().empty());
    auto stripes = surface.capture_wires();
    ASSERT_TRUE(stripes) << stripes.error().what();
    EXPECT_EQ(stripes->size(), 6u);  // Existing wires only; no lingering preview.
}

const GameTestRegistration
    WIRE_DIRECTION("WirePane", "DrawsBothVisitOrdersAndReciprocalWires", [](GameTest& fixture) {
        run_surface_scenario(fixture, exercise_wire_direction);
    });
const GameTestRegistration
    WIRE_OFFSCREEN("WirePane", "DrawsOutputOnlyWithIndependentEdgeColors", [](GameTest& fixture) {
        run_surface_scenario(fixture, exercise_wire_offscreen);
    });
const GameTestRegistration
    WIRE_OVERLAP("WirePane", "ResolvesTheSameOverlappingPendingSourceForUpdateAndRender",
                 [](GameTest& fixture) { run_surface_scenario(fixture, exercise_wire_overlap); });
const GameTestRegistration WIRE_CHAINING("WirePane", "KeepsTheOriginalSourceUntilRightClick",
                                         [](GameTest& fixture) {
                                             run_surface_scenario(fixture, exercise_wire_chaining);
                                         });

void exercise_busy_indicators(GameTest& fixture, Application const& application) {
    auto& root = fixture.root();
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration);
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    ASSERT_TRUE((*configuration)->set("fullscreenResolution", JsonArray{800, 600}));
    ASSERT_TRUE((*configuration)->set("fullscreen", false));
    ASSERT_TRUE((*configuration)->set("borderless", false));
    ASSERT_TRUE((*configuration)->set("speechBubbles", true));
    ASSERT_TRUE((*configuration)->set("interactiveHighlight", true));
    ASSERT_TRUE((*configuration)->set("monochromeLighting", false));
    auto input = Input::create(root);
    auto voice = Voice::create(root, application.app_controller());
    ASSERT_TRUE(input && voice);
    auto context = make_creation_context(root, application, **input);
    ASSERT_TRUE(context) << context.error().what();
    (*context)->bind_voice(**voice);

    auto universe = TestUniverse::create(root, {800, 600});
    ASSERT_TRUE(universe) << universe.error().what();
    auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
    auto client = (*universe)->client();
    auto player = client->main_player();
    player->log().set_intro_complete(true);
    auto id = player->uuid();
    ASSERT_TRUE(id) << id.error().what();
    auto warped = (*universe)->warp_player(ClientShipWorldId(*id));
    ASSERT_TRUE(warped) << warped.error().what();
    auto painter = WorldPainter::create(root);
    auto cinema = Cinematic::create(**context);
    ASSERT_TRUE(painter && cinema);
    (*painter)->camera().set_screen_size(application.renderer()->screen_size());
    auto camera = lua_bindings::make_camera_callbacks(root, (*painter)->camera());
    ASSERT_TRUE(camera && client->set_lua_callbacks("camera", *camera));
    auto interface = MainInterface::create(**context, client, *painter, *cinema);
    ASSERT_TRUE(interface) << interface.error().what();
    auto& ui = **interface;
    auto& panes = ui.pane_manager();

    auto engine = LuaEngine::create();
    auto callbacks = lua_bindings::make_player_callbacks(root, *player);
    ASSERT_TRUE(engine && callbacks);
    auto lua = (*engine)->create_context();
    ASSERT_TRUE(lua && lua->set_callbacks("player", *callbacks));
    auto sample = [&](String const& strongest, JsonArray active, String const& visible,
                      bool hideMenu = false, bool hideChat = false) {
        auto updated = ui.pre_update(1.0f / 60);
        ASSERT_TRUE(updated) << updated.error().what();
        auto state = lua->eval<Json>(R"LUA(
            return {player.busyState(), player.busyStates(),
                    player.busyIndicatorHidden("menu"), player.busyIndicatorHidden("chatting")}
        )LUA");
        ASSERT_TRUE(state) << state.error().what();
        EXPECT_EQ(*state, (JsonArray{strongest, std::move(active), hideMenu, hideChat}));
        auto indicator = player->effects_animator()->state("busy");
        ASSERT_TRUE(indicator) << indicator.error().what();
        EXPECT_EQ(*indicator, visible);
    };
    ASSERT_NO_FATAL_FAILURE(sample("none", {}, "none"));
    ASSERT_TRUE(ui.call_pane("chat", "startChat"));
    ASSERT_EQ(ui.text_input_active(), true);
    ASSERT_NO_FATAL_FAILURE(sample("chatting", {"chatting"}, "chatting"));

    ASSERT_EQ(panes.display_registered_pane(MainInterfacePanes::Inventory), true);
    auto focused = ui.call_pane("chat", "hasFocus");
    ASSERT_TRUE(focused && *focused && **focused == Json(true));
    ASSERT_EQ(ui.text_input_active(), true);
    ASSERT_NO_FATAL_FAILURE(sample("menu", {"menu", "chatting"}, "menu"));

    ASSERT_TRUE(lua->eval<LuaValue>("player.setBusyIndicatorHidden('menu', true)"));
    ASSERT_NO_FATAL_FAILURE(sample("menu", {"menu", "chatting"}, "chatting", true));
    auto rejected = lua->eval<bool>(R"LUA(
        for _, name in ipairs({"none", "unknown"}) do
            assert(not pcall(player.busyIndicatorHidden, name), name)
            assert(not pcall(player.setBusyIndicatorHidden, name, true), name)
        end
        return true
    )LUA");
    ASSERT_TRUE(rejected && *rejected) << (rejected ? "" : rejected.error().what());
    ASSERT_TRUE(lua->eval<LuaValue>("player.setBusyIndicatorHidden('chatting', true)"));
    ASSERT_NO_FATAL_FAILURE(sample("menu", {"menu", "chatting"}, "none", true, true));
    ASSERT_TRUE(lua->eval<LuaValue>("player.setBusyIndicatorHidden('menu', false)"));
    ASSERT_NO_FATAL_FAILURE(sample("menu", {"menu", "chatting"}, "menu", false, true));

    ASSERT_EQ(panes.dismiss_registered_pane(MainInterfacePanes::Inventory), true);
    ASSERT_NO_FATAL_FAILURE(sample("chatting", {"chatting"}, "none", false, true));
    ASSERT_TRUE(lua->eval<LuaValue>("player.setBusyIndicatorHidden('chatting', false)"));
    ASSERT_NO_FATAL_FAILURE(sample("chatting", {"chatting"}, "chatting"));
    ASSERT_TRUE(ui.call_pane("chat", "stopChat"));
    ASSERT_EQ(ui.text_input_active(), false);
    ASSERT_NO_FATAL_FAILURE(sample("none", {}, "none"));
}

const GameTestRegistration BUSY_INDICATORS(
    "MainInterface", "MenuAndChatFocusKeepRawPriorityWhenIndicatorsAreHidden",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_busy_indicators); });

void exercise_character_focus_handoff(GameTest& fixture, Application const& application) {
    auto& root = fixture.root();
    auto configuration = root.configuration();
    ASSERT_TRUE(configuration);
    ASSERT_TRUE((*configuration)->set("bindings", JsonObject{}));
    ASSERT_TRUE((*configuration)->set("fullscreenResolution", JsonArray{800, 600}));
    ASSERT_TRUE((*configuration)->set("fullscreen", false));
    ASSERT_TRUE((*configuration)->set("borderless", false));
    ASSERT_TRUE((*configuration)->set("speechBubbles", true));
    ASSERT_TRUE((*configuration)->set("interactiveHighlight", true));
    ASSERT_TRUE((*configuration)->set("monochromeLighting", false));
    auto input = Input::create(root);
    auto voice = Voice::create(root, application.app_controller());
    auto context = GuiContext::create(root, std::make_shared<Mixer>(root.logger(), 44100, 2),
                                      application.app_controller());
    ASSERT_TRUE(input && voice && context);
    (*context)->bind_input(**input);
    (*context)->bind_voice(**voice);
    ASSERT_TRUE((*context)->render_init(application.renderer()));

    auto universe = TestUniverse::create(root, {800, 600});
    ASSERT_TRUE(universe) << universe.error().what();
    auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
    auto client = (*universe)->client();
    auto primary = client->main_player();
    primary->log().set_intro_complete(true);
    auto primaryId = primary->uuid();
    ASSERT_TRUE(primaryId) << primaryId.error().what();
    auto warped = (*universe)->warp_player(ClientShipWorldId(*primaryId));
    ASSERT_TRUE(warped) << warped.error().what();
    auto world = client->world_client();
    ASSERT_TRUE(world && world->in_world());

    auto items = root.content().get<ItemDatabase>();
    auto objects = root.content().get<ObjectDatabase>();
    auto factory = root.content().get<PlayerFactory>();
    auto assets = root.assets();
    ASSERT_TRUE(items && objects && factory && assets);
    auto secondarySave = (*factory)->create();
    ASSERT_TRUE(secondarySave) << secondarySave.error().what();
    ASSERT_TRUE((*secondarySave)->set_name("Second UI pilot"));
    ASSERT_TRUE((*secondarySave)->finalize_creation());
    (*secondarySave)->log().set_intro_complete(true);
    auto secondaryId = (*secondarySave)->uuid();
    ASSERT_TRUE(secondaryId) << secondaryId.error().what();
    auto drag = ItemDescriptor::create("bandage", 3, JsonObject{{"handoffProbe", "old"}});
    auto stock = ItemDescriptor::create("bandage", 7, JsonObject{{"handoffProbe", "new"}});
    ASSERT_TRUE(drag && stock);
    String const bagName = "mainBag";
    auto bagSlot = BagSlot{bagName, 0};
    auto secondaryItem = (*items)->item(*stock);
    ASSERT_TRUE(secondaryItem) << secondaryItem.error().what();
    ASSERT_EQ((*secondarySave)->inventory()->set_item(bagSlot, *secondaryItem), true);
    ASSERT_TRUE(client->player_storage()->save_player(**secondarySave));
    using Operation = UniverseClient::CharacterOperation;
    auto add = client->request_character(Operation::Add, *secondaryId);
    ASSERT_TRUE((*universe)->update());
    ASSERT_EQ(add.status(), RpcPromiseStatus::Succeeded);
    ASSERT_EQ(client->secondary_players().size(), 1u);
    auto secondary = client->secondary_players().front();
    ASSERT_NE(primary, secondary);
    ASSERT_TRUE(secondary->in_world());
    ASSERT_TRUE(secondary->inventory()->select_action_bar_location(std::monostate{}));
    auto oldSelection = primary->inventory()->selected_action_bar_location();

    auto painter = WorldPainter::create(root);
    auto cinema = Cinematic::create(**context);
    ASSERT_TRUE(painter && cinema);
    (*painter)->camera().set_screen_size(application.renderer()->screen_size());
    auto camera = lua_bindings::make_camera_callbacks(root, (*painter)->camera());
    ASSERT_TRUE(camera) << camera.error().what();
    ASSERT_TRUE(client->set_lua_callbacks("camera", *camera));
    auto interface = MainInterface::create(**context, client, *painter, *cinema);
    ASSERT_TRUE(interface) << interface.error().what();
    auto& ui = **interface;
    auto& panes = ui.pane_manager();
    // Use the real UniverseClient request and MainInterface reset hooks. The
    // SDL fixture owns the surface, not ClientApplication's input/camera caches.
    auto uiPlayer = primary;
    client->player_reload_pre_callback() = [&](bool reset) {
        return reset ? ui.prepare_player_reload() : std::expected<void, StarException>{};
    };
    client->player_reload_callback() = [&](bool reset) {
        auto player = client->main_player();
        bool replaced = player != uiPlayer;
        uiPlayer = std::move(player);
        return ui.finish_player_reload(reset, replaced);
    };
    auto clearCallbacks = make_scope_exit([&] {
        client->player_reload_pre_callback() = {};
        client->player_reload_callback() = {};
    });

    ASSERT_TRUE(ui.handle_interact_action(
        {InteractActionType::ShowPopup, primary->entity_id(),
         JsonObject{{"message", "Only the first pilot should see this"}, {"sound", ""}}}));
    ASSERT_TRUE(ui.update(1.0f / 60));
    auto popup = ui.find_registered_pane("popup");
    auto actionBar = ui.find_registered_pane("ActionBar");
    ASSERT_TRUE(popup && *popup && panes.is_displayed(*popup));
    ASSERT_TRUE(actionBar && *actionBar && panes.is_displayed(*actionBar));

    auto mainGridName =
        (*assets)
            ->json("/interface/windowconfig/playerinventory.config:bagConfig.mainBag.itemGrid")
            .and_then(&Json::as<String>);
    auto hitBox =
        (*assets)->json("/interface.config:itemDraggableArea").and_then(json_decode<RectI>);
    ASSERT_TRUE(mainGridName && hitBox);
    auto clickFirstSlot = [&](ItemGridWidget& grid,
                              MouseButton button) -> std::expected<bool, StarException> {
        auto slot = grid.item_widget_at(std::size_t{0});
        if (!slot)
            return std::unexpected(StarException("Expected a visible first item slot"));
        auto point = (Vec2F(slot->screen_position() + hitBox->center()) + Vec2F(0.25f, 0.25f)) *
                     (*context)->interface_scale();
        return grid.send_event(MouseButtonDownEvent{button, point});
    };
    auto oldInventory = panes.registered_pane(MainInterfacePanes::Inventory);
    ASSERT_TRUE(oldInventory && *oldInventory);
    auto object = (*objects)->create_object("woodenchest",
                                            JsonObject{{"clientEntityMode", "ClientMasterAllowed"},
                                                       {"scripts", JsonArray{}},
                                                       {"initialItems", Json()},
                                                       {"treasurePools", Json()}});
    ASSERT_TRUE(object) << object.error().what();
    auto chest = as<ContainerObject>(*object);
    ASSERT_TRUE(chest);
    ASSERT_TRUE(chest->set_tile_position(Vec2I::floor(primary->position()) + Vec2I(1, 0)));
    ASSERT_TRUE(world->add_entity(chest));
    ASSERT_TRUE(chest->is_master());
    {
        // Revoke between a real take and delivery. Closing the pane must not
        // discard its receipt or let a late interaction reopen the chest.
        bool const admin = primary->is_admin();
        primary->set_admin(false);
        auto unit = stock->singular();
        auto item = (*items)->item(unit);
        ASSERT_TRUE(item);
        ASSERT_TRUE(chest->put_items(0, *item));
        InteractAction open{InteractActionType::OpenContainer, chest->entity_id(), Json()};
        ASSERT_TRUE(ui.handle_interact_action(open));
        auto pane = as<ContainerPane>(panes.top_pane({PaneLayer::Window}));
        ASSERT_TRUE(pane);
        auto grid = pane->require_child<ItemGridWidget>("itemGrid");
        ASSERT_TRUE(grid);
        Widget& widget = *pane;
        ASSERT_TRUE(widget.update(0));
        ASSERT_EQ(clickFirstSlot(**grid, MouseButton::Right), true);
        auto permission = [&](WorldPermissionType type, bool grant) {
            return std::make_shared<WorldPermissionsUpdate>(type, grant);
        };
        ASSERT_TRUE(
            world->handle_incoming_packets({permission(WorldPermissionType::Build, false),
                                            permission(WorldPermissionType::Containers, false)}));
        ASSERT_TRUE(world->remove_entity(chest->entity_id(), false));
        ASSERT_TRUE(chest->in_world());
        auto denied = world->interact(
            {primary->entity_id(), primary->position(), chest->entity_id(), chest->position()});
        ASSERT_TRUE(denied);
        EXPECT_EQ(denied->failed(), true);
        // A click can still reach the old grid before the next pane update.
        auto held = (*items)->item(unit);
        ASSERT_TRUE(held);
        ASSERT_TRUE(primary->inventory()->set_swap_slot_item(*held));
        ASSERT_EQ(clickFirstSlot(**grid, MouseButton::Left), true);
        EXPECT_EQ(primary->inventory()->swap_slot_item(), *held);
        ASSERT_TRUE(primary->inventory()->set_swap_slot_item({}));
        ASSERT_TRUE(ui.update(1.0f / 60));
        EXPECT_FALSE(panes.is_displayed(pane));
        EXPECT_FALSE(panes.is_displayed(*oldInventory));
        EXPECT_EQ(primary->has_count_of_item(unit, true), 1u);
        ASSERT_TRUE(ui.handle_interact_action(open));
        EXPECT_FALSE(as<ContainerPane>(panes.top_pane({PaneLayer::Window})));
        EXPECT_FALSE(panes.is_displayed(*oldInventory));
        ASSERT_TRUE(
            world->handle_incoming_packets({permission(WorldPermissionType::Containers, true),
                                            permission(WorldPermissionType::Build, true)}));
        primary->set_admin(admin);
        auto received = primary->take_item(unit, false, true);
        ASSERT_TRUE(received);
        EXPECT_EQ(received->count(), 1u);
        auto empty = chest->item_bag()->at(0);
        ASSERT_TRUE(empty);
        EXPECT_FALSE(*empty);
    }
    auto draggedItem = (*items)->item(*drag);
    ASSERT_TRUE(draggedItem) << draggedItem.error().what();
    ASSERT_EQ(primary->inventory()->set_item(bagSlot, *draggedItem), true);
    ASSERT_EQ(panes.display_registered_pane(MainInterfacePanes::Inventory), true);
    auto oldGrid = (*oldInventory)->require_child<ItemGridWidget>(*mainGridName);
    ASSERT_TRUE(oldGrid) << oldGrid.error().what();
    ASSERT_EQ(clickFirstSlot(**oldGrid, MouseButton::Left), true);
    ASSERT_EQ(primary->inventory()->swap_slot_item(), *draggedItem);

    auto chestStock = (*items)->item(drag->with_count(2));
    ASSERT_TRUE(chestStock) << chestStock.error().what();
    auto stocked = chest->put_items(0, *chestStock);
    ASSERT_TRUE(stocked) << stocked.error().what();
    ASSERT_TRUE(
        ui.handle_interact_action({InteractActionType::OpenContainer, chest->entity_id(), Json()}));
    auto chestPane = as<ContainerPane>(panes.top_pane({PaneLayer::Window}));
    ASSERT_TRUE(chestPane);
    auto chestGrid = chestPane->require_child<ItemGridWidget>("itemGrid");
    ASSERT_TRUE(chestGrid) << chestGrid.error().what();
    {
        auto gauge = FuelWidget::create(**context);
        ASSERT_TRUE(gauge);
        ASSERT_TRUE(chestPane->add_child("fuelGauge", *gauge));
        auto fuel = ItemDescriptor::create("bandage", 3, JsonObject{{"fuelAmount", 5}});
        ASSERT_TRUE(fuel);
        auto stack = (*items)->item(*fuel);
        ASSERT_TRUE(stack);
        ASSERT_TRUE(chest->put_items(1, *stack));
        Widget& pane = *chestPane;
        ASSERT_TRUE(pane.update(0));
        auto displayed = (*chestGrid)->item_at(std::size_t{1});
        ASSERT_TRUE(displayed && *displayed);
        EXPECT_EQ((*displayed)->count(), 3u);
        ASSERT_TRUE(chest->take_items(1, 1));
        ASSERT_TRUE(pane.update(0));
        EXPECT_EQ((*displayed)->count(), 2u);
        ASSERT_TRUE(chest->take_items(1, 2));
        ASSERT_TRUE(pane.update(0));
        auto emptied = (*chestGrid)->item_at(std::size_t{1});
        ASSERT_TRUE(emptied);
        EXPECT_FALSE(*emptied);
        ASSERT_TRUE(chestPane->remove_child("fuelGauge"));
    }
    ASSERT_EQ(clickFirstSlot(**chestGrid, MouseButton::Right), true);

    auto finishControl =
        [&](RpcPromise<Json> const& request) -> std::expected<void, StarException> {
        // Pump the network fence without delivering MainInterface's container reply.
        for (unsigned tick = 0; tick != 120; ++tick) {
            if (auto updated = (*universe)->update(); !updated)
                return updated;
            auto finished = request.finished();
            if (!finished)
                return std::unexpected(std::move(finished.error()));
            if (*finished)
                return {};
        }
        return std::unexpected(StarException("Timed out waiting for character control"));
    };

    // The real local chest already fulfilled the take; its result still belongs
    // to the original player's UI and has not been delivered by MainInterface.
    auto early = client->request_character(Operation::Control, *secondaryId);
    auto earlyFinished = finishControl(early);
    ASSERT_TRUE(earlyFinished) << earlyFinished.error().what();
    ASSERT_EQ(early.status(), RpcPromiseStatus::Failed);
    auto reason = early.error();
    ASSERT_TRUE(reason && *reason);
    EXPECT_NE((**reason).utf8().find("container transaction is pending"), std::string_view::npos);
    EXPECT_EQ(client->main_player(), primary);
    EXPECT_TRUE(panes.is_displayed(chestPane));
    EXPECT_TRUE(panes.is_displayed(*popup));

    auto drained = ui.update(1.0f / 60);
    ASSERT_TRUE(drained) << drained.error().what();
    ASSERT_TRUE(primary->inventory()->swap_slot_item());
    EXPECT_EQ(primary->inventory()->swap_slot_item()->count(), 4u);

    auto primaryInventory = primary->inventory();
    auto blockerDescriptor =
        ItemDescriptor::create("bandage", 1, JsonObject{{"handoffProbe", "blocker"}});
    ASSERT_TRUE(blockerDescriptor) << blockerDescriptor.error().what();
    auto blocker = (*items)->item(*blockerDescriptor);
    ASSERT_TRUE(blocker) << blocker.error().what();
    auto bagDefinitions =
        (*assets)->json("/player.config:inventory.itemBags").and_then(&Json::as<JsonObject>);
    ASSERT_TRUE(bagDefinitions) << bagDefinitions.error().what();
    for (auto const& [name, definition] : *bagDefinitions) {
        auto allowed = primaryInventory->item_allowed_in_bag(*draggedItem, name);
        ASSERT_TRUE(allowed) << allowed.error().what();
        if (!*allowed)
            continue;
        auto bag = primaryInventory->bag_contents(name);
        ASSERT_TRUE(bag);
        for (std::size_t i = 0; i != bag->size(); ++i) {
            auto existing = bag->at(i);
            ASSERT_TRUE(existing) << existing.error().what();
            if (*existing)
                continue;
            auto stack = (*blocker)->clone();
            ASSERT_TRUE(stack) << stack.error().what();
            ASSERT_EQ(primaryInventory->set_item(BagSlot{name, static_cast<std::uint8_t>(i)},
                                                 *stack),
                      true);
        }
    }
    auto full = client->request_character(Operation::Control, *secondaryId);
    auto fullFinished = finishControl(full);
    ASSERT_TRUE(fullFinished) << fullFinished.error().what();
    ASSERT_EQ(full.status(), RpcPromiseStatus::Failed);
    auto fullReason = full.error();
    ASSERT_TRUE(fullReason && *fullReason);
    EXPECT_NE((**fullReason).utf8().find("item held by the cursor"), std::string_view::npos);
    EXPECT_EQ(client->main_player(), primary);
    ASSERT_TRUE(primaryInventory->swap_slot_item());
    EXPECT_EQ(primaryInventory->swap_slot_item()->count(), 4u);
    EXPECT_TRUE(panes.is_displayed(*oldInventory));
    EXPECT_TRUE(panes.is_displayed(chestPane));
    auto drops =
        world->query<ItemDrop>(RectF::with_center(primary->position(), Vec2F::filled(16.0f)));
    ASSERT_TRUE(drops) << drops.error().what();
    EXPECT_FALSE(std::ranges::any_of(*drops, [&](auto const& drop) {
        return drop->item()->matches(*drag, true);
    }));
    ASSERT_EQ(primaryInventory->set_item(bagSlot, {}), true);

    auto control = client->request_character(Operation::Control, *secondaryId);
    auto controlFinished = finishControl(control);
    ASSERT_TRUE(controlFinished) << controlFinished.error().what();
    ASSERT_EQ(control.status(), RpcPromiseStatus::Succeeded);
    EXPECT_EQ(client->main_player(), secondary);
    EXPECT_TRUE(primary->in_world());
    EXPECT_FALSE(primary->inventory()->swap_slot_item());
    EXPECT_EQ(primary->inventory()->has_count_of_item(*drag, true), 4u);
    EXPECT_FALSE(secondary->inventory()->swap_slot_item());
    EXPECT_EQ(secondary->inventory()->has_count_of_item(*drag, true), 0u);
    EXPECT_FALSE(panes.is_displayed(chestPane));
    EXPECT_FALSE(panes.is_displayed(*oldInventory));
    EXPECT_FALSE(panes.is_displayed(*popup));
    auto retired = ui.find_registered_pane("popup");
    ASSERT_TRUE(retired) << retired.error().what();
    EXPECT_FALSE(*retired);

    auto retained = ui.find_registered_pane("ActionBar");
    ASSERT_TRUE(retained && *retained);
    EXPECT_EQ(*retained, *actionBar);
    EXPECT_TRUE(panes.is_displayed(*retained));
    auto selected = ui.call_pane("ActionBar", "essentialClick", {"essentialBar1"});
    ASSERT_TRUE(selected) << selected.error().what();
    EXPECT_EQ(secondary->inventory()->selected_action_bar_location(),
              SelectedActionBarLocation(EssentialItem::BeamAxe));
    EXPECT_EQ(primary->inventory()->selected_action_bar_location(), oldSelection);

    auto rebound = panes.registered_pane(MainInterfacePanes::Inventory);
    ASSERT_TRUE(rebound && *rebound);
    EXPECT_NE(*rebound, *oldInventory);
    auto secondaryGrid = (*rebound)->require_child<ItemGridWidget>(*mainGridName);
    ASSERT_TRUE(secondaryGrid) << secondaryGrid.error().what();
    EXPECT_EQ((*secondaryGrid)->bag(), secondary->inventory()->bag_contents(bagName));
    auto visibleStock = (*secondaryGrid)->item_at(std::size_t{0});
    ASSERT_TRUE(visibleStock && *visibleStock);
    EXPECT_EQ((*visibleStock)->descriptor(), *stock);
}

const GameTestRegistration CHARACTER_FOCUS_HANDOFF(
    "CharacterControl", "FocusHandoffRetiresOldUiAndReturnsContainerReply",
    [](GameTest& fixture) { run_surface_scenario(fixture, exercise_character_focus_handoff); });

}  // namespace
#endif
