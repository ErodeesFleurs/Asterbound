import std;
import star.json;
import star.ordered_map;
import star.io_device;
import star.list;
import star.hash;
import star.data_stream;
import star.ref_ptr;
import star.logging;
import star.format;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.content_runtime;
import star.algorithm;
import star.input;
import star.input_event;
import star.input_lua_bindings;
import star.file;
import star.game_test;
import star.lua;
import star.lua_converters;
import star.lua_root;
import star.random;
import star.string;
import star.statistics;
import star.collision_block;
import star.game_types;
import star.map;
import star.material_database;
import star.material_types;
import star.rect;
import star.tile_modification;
import star.tile_damage;
import star.vector;
import star.world_server;
import star.object;
import star.object_database;
import star.world_tiles;
import star.drawable;
import star.liquid_types;
import star.set;
import star.world_geometry;
import star.item;
import star.item_database;
import star.inventory_types;
import star.interaction_types;
import star.player_inventory;
import star.player;
import star.player_types;
import star.humanoid;
import star.particle;
import star.player_factory;
import star.player_log;
import star.radio_message_database;
import star.world_parameters;
import star.world_template;
import star.net_compatibility;
import star.net_element;
import star.item_descriptor;
import star.casting;
import star.entity;
import star.net_packets;
import star.test_universe;
import star.universe_client;
import star.universe_server;
import star.client_context;
import star.rpc_promise;
import star.message_types;
import star.uuid;
import star.mixer;
import star.world_client;
import star.sky;
import star.sky_parameters;
import star.sky_types;
import star.world_render_data;
import star.entity_rendering_types;
import star.warping;
import star.data_stream_devices;
import star.byte_array;
import star.data_stream_extra;
import star.net_element_top;
import star.root_test_support;

#include "gtest/gtest.h"

using namespace Star;
using namespace Star::root_test_support;

namespace {

const GameTestRegistration
    ALT_MUSIC_LIFECYCLE("WorldClientTest", "AltMusicStopAndWorldChange", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto universe = TestUniverse::create(root, {100, 100});
        ASSERT_TRUE(universe) << universe.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
        auto player = (*universe)->client()->main_player();
        auto uuid = player->uuid();
        ASSERT_TRUE(uuid) << uuid.error().what();
        ASSERT_TRUE((*universe)->warp_player(ClientShipWorldId(*uuid)));
        ASSERT_TRUE((*universe)->client()->player_on_own_ship());
        auto world = (*universe)->world_client();
        ASSERT_TRUE(world);

        String const path = "/sfx/interface/voice_on.ogg";
        auto assets = root.assets();
        ASSERT_TRUE(assets) << assets.error().what();
        // update_ambient uses nonblocking asset reads. Keep the real clip loaded.
        auto clip = (*assets)->audio(path);
        ASSERT_TRUE(clip) << clip.error().what();
        constexpr int ALT_LOOPS = 1234;
        JsonArray const playArgs{JsonArray{path}, 0, ALT_LOOPS};
        auto takeAltVoice = [&]() -> std::shared_ptr<AudioInstance> {
            for (auto& voice : world->pull_pending_music()) {
                if (voice->loops() == ALT_LOOPS)
                    return std::move(voice);
            }
            return {};
        };
        ASSERT_TRUE(player->receive_message(SERVER_CONNECTION_ID, "playAltMusic", playArgs));
        ASSERT_TRUE(world->update(1.0f / 60.0f));
        auto first = takeAltVoice();
        ASSERT_TRUE(first);

        Mixer mixer(root.logger(), 8000, 1);
        ASSERT_TRUE(mixer.play(first));
        first->set_volume(1.0f);  // Start the measured fade at full gain.
        ASSERT_TRUE(player->receive_message(SERVER_CONNECTION_ID, "stopAltMusic", {0.25}));
        ASSERT_TRUE(world->update(1.0f / 60.0f));
        EXPECT_FALSE(takeAltVoice());
        std::array<std::int16_t, 1000> samples{};
        ASSERT_TRUE(mixer.read(samples, samples.size()));
        EXPECT_FALSE(first->finished());
        ASSERT_TRUE(mixer.read(samples, samples.size()));
        EXPECT_TRUE(first->finished());
        ASSERT_TRUE(world->update(1.0f / 60.0f));
        EXPECT_FALSE(takeAltVoice()) << "The finished alternate track must not restart";

        ASSERT_TRUE(player->receive_message(SERVER_CONNECTION_ID, "playAltMusic", playArgs));
        ASSERT_TRUE(world->update(1.0f / 60.0f));
        auto second = takeAltVoice();
        ASSERT_TRUE(second);
        ASSERT_TRUE(mixer.play(second));
        second->set_volume(1.0f);
        auto destination = InstanceWorldId("outpost");
        ASSERT_TRUE((*universe)->warp_player(destination));
        ASSERT_EQ((*universe)->current_player_world(), WorldId(destination));
        ASSERT_EQ(world, (*universe)->world_client());
        ASSERT_TRUE(mixer.read(samples, samples.size()));
        EXPECT_TRUE(second->finished()) << "World reset must cancel the active voice";
        ASSERT_TRUE(world->update(1.0f / 60.0f));
        EXPECT_FALSE(takeAltVoice()) << "The new world must not inherit the old playlist";
    });

const GameTestRegistration PRESENTATION_MESSAGE_FAILURES(
    "WorldClientTest", "PresentationMessageFailuresSettleBothPeers", [](GameTest& fixture) {
        auto universe = TestUniverse::create(fixture.root(), {100, 100});
        ASSERT_TRUE(universe) << universe.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
        auto player = (*universe)->client()->main_player();
        auto uuid = player->uuid();
        ASSERT_TRUE(uuid);
        ASSERT_TRUE((*universe)->warp_player(ClientShipWorldId(*uuid)));
        auto world = (*universe)->world_client();
        auto owner = connection_for_entity(player->entity_id());
        ASSERT_TRUE(owner);

        String const path = "/sfx/interface/voice_on.ogg";
        Json const invalidRadioVariant = JsonObject{{"text", JsonArray{}}};
        Json const invalidRadio =
            JsonObject{{"messageId", "radio-invalid-unselected"},
                       {"speciesMessage",
                        JsonObject{{"radio-regression-unselected", invalidRadioVariant}}}};
        std::pair<String, JsonArray> const invalid[] =
            {{"playCinematic", {}},
             {"playCinematic", {Json{}}},
             {"playCinematic", {JsonObject{}, 1}},
             {"playAltMusic", {Json(JsonArray{path, JsonObject{}})}},
             {"playAltMusic", {path, "slow"}},
             {"playAltMusic", {path, 0, 1e30}},
             {"playAltMusic", {path + ":subpath"}},
             {"stopAltMusic", {Json(JsonArray{})}},
             {"queueRadioMessage",
              {JsonObject{{"messageId", "radio-invalid"}, {"text", JsonArray{}}}}},
             {"queueRadioMessage",
              {JsonObject{{"messageId", "radio-invalid"}, {"speciesMessage", 3}}}},
             {"queueRadioMessage", {"radio-regression-missing-name"}},
             {"queueRadioMessage", {invalidRadio}}};

        // The relay must answer the original calling client's UUID (even for null
        // cinematics), rather than forwarding or losing the request.
        std::vector<RpcPromise<Json>> fromClient, fromServer;
        for (auto const& [message, args] : invalid) {
            auto sent = world->send_entity_message(String("missing-presentation-test-entity"),
                                                   message, args);
            ASSERT_TRUE(sent);
            fromClient.push_back(std::move(*sent));
        }

        // A server-originated request bypasses the relay check. Exercise the real
        // player and original server keepers, including a success after the errors.
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (fromServer.empty() && std::chrono::steady_clock::now() < deadline) {
            ASSERT_TRUE((*universe)->update());
            auto sent =
                (*universe)
                    ->server()
                    ->execute_for_client(*owner,
                                         [&](WorldServer& server, std::shared_ptr<Player> remote)
                                             -> std::expected<void, StarException> {
                                             auto send = [&](String const& message,
                                                             JsonArray const& args)
                                                 -> std::expected<void, StarException> {
                                                 auto result =
                                                     server.send_entity_message(remote->entity_id(),
                                                                                message, args);
                                                 if (!result)
                                                     return std::unexpected(
                                                         std::move(result.error()));
                                                 fromServer.push_back(std::move(*result));
                                                 return {};
                                             };
                                             for (auto const& [message, args] : invalid) {
                                                 if (auto result = send(message, args); !result)
                                                     return result;
                                             }
                                             if (auto result =
                                                     send("unhandled-presentation-test-message",
                                                          {});
                                                 !result)
                                                 return result;
                                             if (auto result =
                                                     send("queueRadioMessage",
                                                          {JsonObject{{"messageId",
                                                                       "radio-after-errors"},
                                                                      {"important", true},
                                                                      {"portraitImage", ""},
                                                                      {"text", "Received"}}});
                                                 !result)
                                                 return result;
                                             return send("playCinematic",
                                                         {JsonObject{{"test", true}}});
                                         });
            ASSERT_TRUE(sent) << sent.error().what();
        }
        ASSERT_EQ(fromServer.size(), std::size(invalid) + 3);
        while (std::chrono::steady_clock::now() < deadline) {
            if (std::ranges::all_of(fromClient,
                                    [](auto const& p) { return p.finished() == true; }) &&
                std::ranges::all_of(fromServer, [](auto const& p) { return p.finished() == true; }))
                break;
            ASSERT_TRUE((*universe)->update());
        }
        for (std::size_t i = 0; i < std::size(invalid); ++i) {
            SCOPED_TRACE(i);
            auto reason = fromClient[i].error();
            ASSERT_TRUE(reason && *reason);
            EXPECT_NE(**reason, String("Unknown entity"));
            EXPECT_NE(**reason, String("Message not handled by entity"));
            auto serverReason = fromServer[i].error();
            ASSERT_TRUE(serverReason);
            EXPECT_EQ(*serverReason, *reason);
        }
        auto unhandled = fromServer[std::size(invalid)].error();
        ASSERT_TRUE(unhandled && *unhandled);
        EXPECT_EQ(**unhandled, "Message not handled by entity");
        auto radioResponse = fromServer[std::size(invalid) + 1].result();
        ASSERT_TRUE(radioResponse && *radioResponse);
        EXPECT_TRUE((**radioResponse).is_null());
        auto queued = player->pull_pending_radio_message();
        ASSERT_TRUE(queued && *queued);
        EXPECT_EQ((**queued).messageId, "radio-after-errors");
        auto accepted = fromServer.back().result();
        ASSERT_TRUE(accepted && *accepted);
        EXPECT_TRUE((**accepted).is_null());
        EXPECT_TRUE((*universe)->client()->is_connected());

        // Rejection is transactional. A malformed replacement cannot discard a
        // previously queued request; a single string track is not an empty list.
        ASSERT_TRUE(
            world->send_entity_message(player->entity_id(), "playAltMusic", {path, 0.25, 2}));
        auto bad = world->send_entity_message(player->entity_id(), "playAltMusic",
                                              {Json(JsonArray{path, 7})});
        ASSERT_TRUE(bad);
        EXPECT_EQ(bad->failed(), true);
        auto pending = player->pull_pending_alt_music();
        ASSERT_TRUE(pending && pending->tracks);
        EXPECT_EQ(*pending->tracks, StringList{path});
        EXPECT_EQ(pending->loops, 2);
        EXPECT_EQ(pending->fadeTime, 0.25f);
        // Unrelated native errors are not mistaken for a rejected cosmetic RPC.
        EXPECT_FALSE(world->send_entity_message(player->entity_id(), "recordEvent", {}));
    });

const GameTestRegistration MISSING_DEATH_BURST(
    "WorldClientTest", "MissingPlayerDeathBurstPreservesDropsAndRemoval", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto universe = TestUniverse::create(root, {100, 100});
        ASSERT_TRUE(universe);
        auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
        auto uuid = (*universe)->client()->main_player()->uuid();
        ASSERT_TRUE(uuid);
        ASSERT_TRUE((*universe)->warp_player(ClientShipWorldId(*uuid)));
        auto world = (*universe)->world_client();
        ASSERT_EQ(world->disable_death_drops(), false);
        auto factory = root.content().get<PlayerFactory>();
        ASSERT_TRUE(factory);
        auto created = (*factory)->create();
        ASSERT_TRUE(created);
        auto player = std::move(*created);
        auto const& client = (*universe)->client();
        player->set_client_context(client->client_context());
        player->set_statistics(client->statistics());
        player->set_universe_client(std::ref(*client));
        ASSERT_TRUE(player->finalize_creation());
        ASSERT_TRUE(player->set_mode_type(PlayerMode::Hardcore));
        auto items = root.content().get<ItemDatabase>();
        ASSERT_TRUE(items);
        auto descriptor = ItemDescriptor::create("dirtmaterial", 1);
        ASSERT_TRUE(descriptor);
        auto item = (*items)->item(*descriptor);
        ASSERT_TRUE(item && *item);
        ASSERT_TRUE(player->inventory()->set_swap_slot_item(*item));
        String const burst = "unconfigured-test-death-burst";
        ASSERT_TRUE(player->set_humanoid_parameter("deathParticles", Json(burst)));
        ASSERT_TRUE(player->refresh_humanoid_parameters());
        ASSERT_TRUE(world->add_entity(player));
        ASSERT_EQ(player->humanoid()->default_death_particles(), burst);
        ASSERT_FALSE(player->humanoid()->particles(burst));

        auto const deaths = player->log().death_count();
        auto const id = player->entity_id();
        std::shared_ptr<EntityCreatePacket> birth;
        for (auto const& packet : world->get_outgoing_packets())
            if (auto create = as<EntityCreatePacket>(packet); create && create->entityId == id)
                birth = std::move(create);
        ASSERT_TRUE(birth);
        ASSERT_TRUE(world->remove_entity(id, true));
        EXPECT_FALSE(world->entity(id));
        EXPECT_FALSE(player->in_world());
        EXPECT_EQ(player->log().death_count(), deaths + 1);
        EXPECT_FALSE(player->inventory()->swap_slot_item());
        std::shared_ptr<EntityDestroyPacket> death;
        bool sentDrop = false;
        for (auto const& packet : world->get_outgoing_packets()) {
            if (auto spawn = as<SpawnEntityPacket>(packet))
                sentDrop |= spawn->entityType == EntityType::ItemDrop;
            if (auto create = as<EntityCreatePacket>(packet))
                sentDrop |= create->entityType == EntityType::ItemDrop;
            if (auto remove = as<EntityDestroyPacket>(packet);
                remove && remove->entityId == id && remove->death)
                death = std::move(remove);
        }
        EXPECT_TRUE(sentDrop);
        ASSERT_TRUE(death);

        // Replay the actual master packets through the replica's immediate or
        // interpolated death path, including its final network state.
        ASSERT_TRUE(world->handle_incoming_packets({birth}));
        auto replica = world->entity(id);
        ASSERT_TRUE(replica && replica->is_slave());
        ASSERT_TRUE(world->handle_incoming_packets({death}));
        for (unsigned tick = 0; tick < 120 && replica->in_world(); ++tick)
            ASSERT_TRUE(world->update(1.0f / 60.0f));
        EXPECT_FALSE(replica->in_world());
        EXPECT_FALSE(world->entity(id));
    });

const GameTestRegistration
    DEATH_DROP_JSON("PlayerModeConfig", "DeathDropPolicyPreservesJsonRules", [](GameTest& fixture) {
        auto makeMode = [](Json value) {
            return PlayerModeConfig::create(JsonObject{{"deathDropItemTypes", std::move(value)}});
        };
        for (Json const& value : {Json{}, Json(JsonObject{}),
                                  Json(JsonObject{{"hunger", Json{}},
                                                  {"allowBeamUpUnderground", Json{}},
                                                  {"reviveCostPercentile", Json{}},
                                                  {"permadeath", Json{}}})}) {
            auto defaults = PlayerModeConfig::create(value);
            if (!fixture.check(bool(defaults),
                               "null or missing mode values retain legacy defaults"))
                return;
            fixture.check(defaults->hunger && !defaults->allowBeamUpUnderground &&
                              defaults->reviveCostPercentile == 0 && !defaults->permadeath &&
                              !defaults->deathDropPolicy.drops_all() &&
                              defaults->deathDropPolicy.selected_types() == std::nullopt,
                          "defaults do not drop inventory");
        }

        auto all = makeMode("all");
        fixture.check(all && all->deathDropPolicy.drops_all(),
                      "only the exact scalar all drops everything");
        for (String const& spelling :
             {String("ALL"), String("material"), String("unexpected-scalar")}) {
            auto none = makeMode(spelling);
            fixture.check(none && !none->deathDropPolicy.drops_all() &&
                              none->deathDropPolicy.selected_types() == std::nullopt,
                          "other scalars select no drops without validating an item type name");
        }
        fixture.check(!makeMode(Json{}) && !makeMode(7) &&
                          !makeMode(JsonArray{"unknown-before-wrong-shape", 7}),
                      "explicit null, non-string scalars and non-string list entries fail at "
                      "configuration load");

        auto empty = makeMode(JsonArray{});
        auto mixed = makeMode(JsonArray{"MATerial", "material", "GENERIC", "generic"});
        auto unknown = makeMode(JsonArray{"material", "all", "later-unknown"});
        if (!fixture.check(empty && mixed && unknown,
                           "all correctly shaped lists load regardless of ItemType names"))
            return;
        auto noMatches = empty->deathDropPolicy.selected_types();
        fixture.check(noMatches && *noMatches && !(**noMatches).contains(ItemType::MaterialItem),
                      "empty list stays a selection with no matching types");
        auto types = mixed->deathDropPolicy.selected_types();
        fixture.check(types && *types && (**types).contains(ItemType::MaterialItem) &&
                          (**types).contains(ItemType::Generic) &&
                          !(**types).contains(ItemType::ActiveItem),
                      "mixed case and duplicates select exactly the named types");
        auto deferred = unknown->deathDropPolicy.selected_types();
        fixture.check(!deferred && std::string_view(deferred.error().what()).find("Key 'all'") !=
                                       std::string_view::npos,
                      "selection reports the first invalid array item, including all used as an "
                      "ItemType");
    });

const GameTestRegistration DEATH_DROP_WORLD(
    "WorldClientTest", "DeathDropPolicyDefersInvalidTypesAndDropsOnlySelectedItems",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        if (!fixture.check(bool(directory), "create death-drop fixture directory"))
            return;
        auto cleanup = make_scope_exit([&] {
            fixture.check(bool(File::remove_all(*directory)),
                          "remove death-drop fixture directory");
        });
        auto settings =
            isolation_settings(fixture.root_settings(), *directory, "death-drop-policy");
        if (!fixture.check(bool(settings), "isolate death-drop configuration"))
            return;
        auto overlay = File::relative_to(*directory, "assets");
        auto modes = File::write_file(String(R"([
    {"op":"add","path":"/casual/deathDropItemTypes","value":["material","unknown-death-drop-item-type"]},
    {"op":"add","path":"/hardcore/deathDropItemTypes","value":["MATerial","material","MATERIAL"]}
  ])"),
                                      File::relative_to(overlay, "playermodes.config.patch"));
        auto instances =
            File::write_file(String(R"([
    {"op":"add","path":"/outpost/disableDeathDrops","value":true}
  ])"),
                             File::relative_to(overlay, "instance_worlds.config.patch"));
        if (!fixture.check(modes && instances, "write isolated mode and instance rules"))
            return;
        auto root = Root::create(std::move(*settings));
        if (!fixture.check(bool(root), "open death-drop fixture root"))
            return;
        auto universe = TestUniverse::create(**root, {100, 100});
        if (!fixture.check(bool(universe),
                           universe ? "connect death-drop fixture" : universe.error().what()))
            return;
        auto close = make_scope_exit(
            [&] { fixture.check(bool((*universe)->close()), "close death-drop fixture"); });

        auto const& client = (*universe)->client();
        auto uuid = client->main_player()->uuid();
        if (!fixture.check(uuid && (*universe)->warp_player(ClientShipWorldId(*uuid)),
                           "enter the enabled ship world"))
            return;
        auto world = (*universe)->world_client();
        auto factory = (*root)->content().get<PlayerFactory>();
        auto database = (*root)->content().get<ItemDatabase>();
        if (!fixture.check(world->disable_death_drops() == false && factory && database,
                           "load enabled-world player and item catalogs"))
            return;
        auto created = (*factory)->create();
        if (!fixture.check(bool(created),
                           "create master test player despite an invalid type in casual rules"))
            return;
        auto player = std::move(*created);
        player->set_client_context(client->client_context());
        player->set_statistics(client->statistics());
        player->set_universe_client(std::ref(*client));
        if (!fixture.check(player->finalize_creation() && player->set_mode_type(PlayerMode::Casual),
                           "publish the invalid selection before death"))
            return;

        auto bagMaterial = ItemDescriptor::create("dirtmaterial", 3);
        auto generic = ItemDescriptor::create("plantfibre", 2);
        if (!fixture.check(bagMaterial && generic &&
                               (*database)->item_type(bagMaterial->name()) ==
                                   ItemType::MaterialItem &&
                               (*database)->item_type(generic->name()) == ItemType::Generic,
                           "use known material and generic item types"))
            return;
        auto inventory = player->inventory();
        auto fillMaterial = [&] {
            auto bag = (*database)->item(*bagMaterial);
            auto swap = (*database)->item(bagMaterial->with_count(1));
            if (!fixture.check(bag && *bag && swap && *swap, "create two distinct material stacks"))
                return false;
            auto leftover = inventory->add_to_bags(*bag);
            return fixture.check(leftover && !*leftover && inventory->set_swap_slot_item(*swap),
                                 "fill a bag and the swap slot");
        };
        auto unselected = (*database)->item(*generic);
        if (!fixture.check(unselected && *unselected &&
                               inventory->add_to_bags(*unselected) == std::shared_ptr<Item>{},
                           "put unselected generic items in a bag") ||
            !fillMaterial())
            return;
        auto const materialCount = [&] { return inventory->has_count_of_item(*bagMaterial); };
        auto const genericCount = [&] { return inventory->has_count_of_item(*generic); };
        auto const countDropPackets = [&] {
            return std::ranges::count_if(world->get_outgoing_packets(),
                                         [](std::shared_ptr<Packet> const& packet) {
                                             if (auto spawn = as<SpawnEntityPacket>(packet))
                                                 return spawn->entityType == EntityType::ItemDrop;
                                             if (auto create = as<EntityCreatePacket>(packet))
                                                 return create->entityType == EntityType::ItemDrop;
                                             return false;
                                         });
        };

        (void)world->get_outgoing_packets();
        if (!fixture.check(bool(world->add_entity(player)), "add test player to the enabled world"))
            return;
        auto id = player->entity_id();
        auto rejected = world->remove_entity(id, true);
        if (!fixture.check(!rejected && std::string_view(rejected.error().what())
                                                .find("unknown-death-drop-item-type") !=
                                            std::string_view::npos,
                           "invalid selection fails only at death in the enabled world"))
            return;
        if (!fixture.check(world->entity(id) == player && materialCount() == 4 &&
                               genericCount() == 2 && countDropPackets() == 0,
                           "error prevents partial inventory drops and player removal"))
            return;
        if (!fixture.check(player->set_mode_type(PlayerMode::Hardcore) &&
                               world->remove_entity(id, true),
                           "retry the death with the valid mode's case-insensitive selection"))
            return;
        fixture
            .check(!world->entity(id) && !player->in_world() && !inventory->swap_slot_item() &&
                       materialCount() == 0 && genericCount() == 2 && countDropPackets() == 2,
                   "selected bags and swap stack drop once each while other item types are kept");

        if (!fixture.check(bool((*universe)->warp_player(InstanceWorldId("outpost"))),
                           "enter patched outpost"))
            return;
        world = (*universe)->world_client();
        (void)world->get_outgoing_packets();
        if (!fixture.check(world->disable_death_drops() == true &&
                               player->set_mode_type(PlayerMode::Casual) && fillMaterial() &&
                               world->add_entity(player),
                           "add player with invalid mode rules to the disabled world"))
            return;
        id = player->entity_id();
        if (!fixture.check(bool(world->remove_entity(id, true)),
                           "disabled world bypasses invalid ItemType names at death"))
            return;
        fixture.check(!world->entity(id) && !player->in_world() && inventory->swap_slot_item() &&
                          materialCount() == 4 && genericCount() == 2 && countDropPackets() == 0,
                      "disabled world removes the player without dropping inventory");
    });

const GameTestRegistration MISSING_FLIGHT_CUES(
    "SkyPresentationTest", "BadCuesAreConsumedAcrossFlightStages", [](GameTest& fixture) {
        auto sky = Sky::create(fixture.root());
        ASSERT_TRUE(sky);
        SkyParameters destination;
        destination.seed = 1234;
        destination.settings =
            JsonObject{{"disembarkPath", JsonArray{}},   {"arrivalPath", JsonArray{}},
                       {"hyperspaceSpeedupTime", 1},     {"flyingTimer", 1},
                       {"hyperspaceSlowdownTime", 1},    {"enterHyperspaceAudioLeadIn", 1},
                       {"exitHyperspaceAudioLeadIn", 1}, {"enterHyperspaceAudio", false},
                       {"exitHyperspaceAudio", false},   {"arrivalAudio", false}};
        auto consume = [&](String const& cue) {
            auto first = (*sky)->pull_sounds();
            ASSERT_TRUE(first);
            EXPECT_TRUE(first->empty());
            // Repair only the cue in the same phase: it must not play late.
            auto repaired = destination;
            repaired.settings =
                json_merge(destination.settings, JsonObject{{cue, "/sfx/interface/voice_on.ogg"}});
            ASSERT_TRUE((*sky)->jump_to(repaired));
            auto second = (*sky)->pull_sounds();
            ASSERT_TRUE(second);
            EXPECT_TRUE(second->empty());
        };
        ASSERT_TRUE((*sky)->start_flying(true, false, destination.settings));
        ASSERT_TRUE((*sky)->update(0.1));
        ASSERT_EQ((*sky)->warp_phase(), WarpPhase::SpeedingUp);
        consume("enterHyperspaceAudio");
        ASSERT_TRUE((*sky)->update(1));
        ASSERT_EQ((*sky)->warp_phase(), WarpPhase::Maintain);
        consume("exitHyperspaceAudio");
        ASSERT_TRUE((*sky)->stop_flying_at(destination));
        ASSERT_TRUE((*sky)->update(1));
        ASSERT_EQ((*sky)->warp_phase(), WarpPhase::SlowingDown);
        ASSERT_TRUE((*sky)->update(1));
        ASSERT_EQ((*sky)->flying_type(), FlyingType::Arriving);
        consume("arrivalAudio");
        ASSERT_TRUE((*sky)->update(1));
        EXPECT_FALSE((*sky)->flying());
        EXPECT_EQ((*sky)->seed(), destination.seed);
    });

const GameTestRegistration VANISHED_WARP_TARGET(
    "UniverseServerTest", "ReturnsAfterSpawnTargetDisappearsDuringWarp", [](GameTest& fixture) {
        auto universe = TestUniverse::create(fixture.root(), {100, 100});
        ASSERT_TRUE(universe) << universe.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
        auto client = (*universe)->client();
        auto player = client->main_player();
        player->log().set_intro_complete(true);
        WorldId const original = InstanceWorldId("outpost");
        ASSERT_TRUE((*universe)->warp_player(original));
        ASSERT_EQ((*universe)->current_player_world(), original);
        auto world = (*universe)->world_client();
        auto owner = connection_for_entity(player->entity_id());
        ASSERT_TRUE(owner);

        // A real client-owned teleporter in the same world passes the spawn check,
        // then removeClient erases it before addClient resolves the unique target.
        String const targetId = "temporary-warp-regression";
        SpawnTarget const target = SpawnTargetUniqueEntity(targetId);
        auto objects = fixture.root().content().get<ObjectDatabase>();
        ASSERT_TRUE(objects);
        auto object =
            (*objects)->create_object("stoneteleporter",
                                      JsonObject{{"clientEntityMode", "ClientMasterAllowed"},
                                                 {"uniqueId", targetId},
                                                 {"unbreakable", true},
                                                 {"scripts", JsonArray{}}});
        ASSERT_TRUE(object) << object.error().what();
        ASSERT_TRUE((*object)->set_tile_position(Vec2I::floor(player->position()) + Vec2I(12, 0)));
        ASSERT_TRUE(world->add_entity(*object));
        ASSERT_TRUE((*object)->is_master());
        bool available = false;
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (!available && std::chrono::steady_clock::now() < deadline) {
            ASSERT_TRUE((*universe)->update());
            auto observed =
                (*universe)
                    ->server()
                    ->execute_for_client(*owner,
                                         [&](WorldServer& server, std::shared_ptr<Player>)
                                             -> std::expected<void, StarException> {
                                             auto valid = server.spawn_target_valid(target);
                                             if (!valid)
                                                 return std::unexpected(std::move(valid.error()));
                                             available = *valid;
                                             return {};
                                         });
            ASSERT_TRUE(observed) << observed.error().what();
        }
        ASSERT_TRUE(available);
        ASSERT_TRUE(client->warp_player(WarpToWorld(original, target), false));
        deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (((*object)->in_world() || !world->in_world() ||
                (*universe)->current_player_world() != original) &&
               std::chrono::steady_clock::now() < deadline) {
            auto updated = (*universe)->update();
            ASSERT_TRUE(updated) << updated.error().what();
        }
        EXPECT_FALSE((*object)->in_world()) << "The original world was never left";
        EXPECT_TRUE(world->in_world());
        EXPECT_EQ((*universe)->current_player_world(), original)
            << "The queued return position must survive the failed join";
        EXPECT_TRUE(client->is_connected());
    });

const GameTestRegistration HIGHLIGHT_SETTINGS_ASSET_INVALIDATION(
    "WorldClientTest", "HighlightSettingsFollowAssetInvalidationAndLiveOption",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory) << directory.error().what();
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        auto settings = isolation_settings(fixture.root_settings(), *directory, "highlights");
        ASSERT_TRUE(settings) << settings.error().what();
        auto path = File::relative_to(settings->assetSources.back(), "highlights.config.patch");
        auto write = [&](String const& contents) { return File::write_file(contents, path); };
        ASSERT_TRUE(write(R"({"interactivePulseAmount":0.5,"interactivePulseRate":0,
                              "inspectionFlickerAmount":0})"));
        auto objectPath =
            File::relative_to(settings->assetSources.back(), "highlight-target.object");
        ASSERT_TRUE(File::write_file(String(R"({
            "objectName":"highlight-target", "hasObjectItem":false,
            "clientEntityMode":"ClientMasterAllowed", "interactAction":"ScriptPane",
            "orientations":[{"imageLayers":[], "spaces":[[0,0]], "anchors":[]}]
        })"),
                                     objectPath));
        auto isolated = Root::create(std::move(*settings));
        ASSERT_TRUE(isolated) << isolated.error().what();
        auto& root = **isolated;

        auto input = Input::create(root);
        ASSERT_TRUE(input) << input.error().what();
        auto universe =
            UniverseClient::create(root, {}, {}, File::relative_to(*directory, "client"));
        ASSERT_TRUE(universe) << universe.error().what();
        auto inputCallbacks = lua_bindings::make_input_callbacks(**input);
        ASSERT_TRUE(inputCallbacks) << inputCallbacks.error().what();
        ASSERT_TRUE((*universe)->set_lua_callbacks("input", *inputCallbacks));
        auto players = root.content().get<PlayerFactory>();
        ASSERT_TRUE(players) << players.error().what();
        auto player = (*players)->create();
        ASSERT_TRUE(player) << player.error().what();
        ASSERT_TRUE((*player)->finalize_creation());
        (*player)->set_admin(true);
        auto uuid = (*player)->uuid();
        ASSERT_TRUE(uuid) << uuid.error().what();
        auto context =
            ClientContext::create(root.logger(), Uuid::nil(), *uuid, MIN_CLIENT_CONNECTION_ID, {});
        ASSERT_TRUE(context) << context.error().what();
        (*player)->set_client_context(*context);
        auto client = WorldClient::create(root, *player, (*universe)->lua_root(), **universe);
        ASSERT_TRUE(client) << client.error().what();
        auto& world = **client;
        auto close = make_scope_exit([&] { EXPECT_TRUE(world.close()); });

        auto worldTemplate = WorldTemplate::create(root, Vec2U{128, 128});
        ASSERT_TRUE(worldTemplate) << worldTemplate.error().what();
        auto templateData = (*worldTemplate)->store();
        ASSERT_TRUE(templateData) << templateData.error().what();
        auto sky = Sky::create(root, (*worldTemplate)->sky_parameters(), false);
        ASSERT_TRUE(sky) << sky.error().what();
        auto skyUpdate = (*sky)->write_update();
        ASSERT_TRUE(skyUpdate) << skyUpdate.error().what();
        auto start = std::make_shared<WorldStartPacket>();
        start->clientId = MIN_CLIENT_CONNECTION_ID;
        start->templateData = std::move(*templateData);
        start->skyData = std::move(skyUpdate->first);
        start->playerStart = start->playerRespawn = {64, 64};
        start->respawnInWorld = true;
        start->worldProperties = JsonObject{};
        auto started = world.handle_incoming_packets({start});
        ASSERT_TRUE(started) << started.error().what();
        world.set_client_window({60, 60, 70, 70});
        world.set_full_bright(true);

        auto objects = root.content().get<ObjectDatabase>();
        ASSERT_TRUE(objects) << objects.error().what();
        Vec2I const target{66, 64};
        auto tiles = std::make_shared<TileArrayUpdatePacket>();
        tiles->min = target;
        NetTile air;
        air.foreground = air.background = EMPTY_MATERIAL_ID;
        air.collision = CollisionKind::None;
        ASSERT_TRUE(tiles->array.set_size({1, 1}, air));
        ASSERT_TRUE(world.handle_incoming_packets({tiles}));
        auto object = (*objects)->create_object("highlight-target");
        ASSERT_TRUE(object) << object.error().what();
        ASSERT_TRUE((*object)->set_tile_position(target));
        ASSERT_TRUE(world.add_entity(*object));
        ASSERT_TRUE((*object)->is_interactive());
        ASSERT_FALSE((*object)->interactive_spaces().empty());
        (*player)->aim(Vec2F(target) + Vec2F::filled(0.5f));
        auto aimed = (*player)->best_interaction_entity(false);
        ASSERT_TRUE(aimed && *aimed);
        ASSERT_EQ((*aimed)->entity_id(), (*object)->entity_id());

        auto config = root.configuration();
        ASSERT_TRUE(config) << config.error().what();
        WorldRenderData frame;
        auto render = [&] { return world.render(frame, 0, std::nullopt, PresentationContext{}); };
        auto isInteractive = [](EntityDrawables const& drawable) {
            return drawable.highlightEffect.type == EntityHighlightEffectType::Interactive;
        };
        auto expectPulse = [&](float level) {
            auto rendered = render();
            ASSERT_TRUE(rendered) << rendered.error().what();
            auto effect = std::ranges::find_if(frame.entityDrawables, isInteractive);
            ASSERT_NE(effect, frame.entityDrawables.end());
            EXPECT_FLOAT_EQ(effect->highlightEffect.level, level);
        };
        auto tick = [&] { return world.update(1.0f / 60.0f); };

        ASSERT_TRUE((*config)->set("interactiveHighlight", true));
        expectPulse(0.75f);
        ASSERT_TRUE((*config)->set("interactiveHighlight", false));
        ASSERT_TRUE(render());
        EXPECT_FALSE(std::ranges::any_of(frame.entityDrawables, isInteractive));
        world.set_interactive_highlight_mode(true);
        ASSERT_TRUE(tick());

        ASSERT_TRUE(write(R"({"interactivePulseAmount":1,"interactivePulseRate":0,
                              "inspectionFlickerAmount":"invalid"})"));
        expectPulse(0.75f);
        ASSERT_TRUE(root.hot_reload());
        expectPulse(0.5f);
        auto badFlicker = tick();
        ASSERT_FALSE(badFlicker);
        EXPECT_TRUE(badFlicker.error().is<JsonException>()) << badFlicker.error().what();

        auto assets = root.assets();
        ASSERT_TRUE(assets) << assets.error().what();
        ASSERT_TRUE(write(R"({"interactivePulseAmount":0.25,"interactivePulseRate":"invalid",
                              "inspectionFlickerAmount":0})"));
        ASSERT_TRUE(root.hot_reload());
        ASSERT_TRUE(tick());
        for (int attempt = 0; attempt < 2; ++attempt) {
            auto badRate = render();
            ASSERT_FALSE(badRate);
            EXPECT_TRUE(badRate.error().is<JsonException>()) << badRate.error().what();
        }
        ASSERT_TRUE(write(R"({"interactivePulseAmount":0.25,"interactivePulseRate":0,
                              "inspectionFlickerAmount":0})"));
        ASSERT_TRUE(root.hot_reload());
        expectPulse(0.875f);

        ASSERT_TRUE(write(R"({"interactivePulseAmount":0.75,"interactivePulseRate":0,
                              "inspectionFlickerAmount":0})"));
        ASSERT_TRUE(root.reload());
        expectPulse(0.625f);
        ASSERT_TRUE(tick());
    });

const GameTestRegistration TILE_ARRAY_PATCH_AND_RESEND(
    "WorldClientTest", "TileArrayPatchesPreserveOtherCellsAndFullResendResetsDamage",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto universe = TestUniverse::create(root, {100, 100});
        ASSERT_TRUE(universe) << universe.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
        (*universe)->client()->main_player()->log().set_intro_complete(true);
        ASSERT_TRUE((*universe)->warp_player(InstanceWorldId("outpost")));
        auto world = (*universe)->world_client();
        ASSERT_TRUE(world && world->in_world());

        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        auto dirt = (*materials)->material_id("dirt");
        ASSERT_TRUE(dirt) << dirt.error().what();
        NetTile air;
        air.foreground = EMPTY_MATERIAL_ID;
        air.background = *dirt;
        air.collision = CollisionKind::None;
        auto solid = air;
        solid.foreground = *dirt;
        solid.collision = CollisionKind::Block;

        constexpr int SIZE = WORLD_SECTOR_SIZE;
        auto const geometry = world->geometry();
        int const width = static_cast<int>(geometry.width());
        int const height = static_cast<int>(geometry.height());
        ASSERT_GT(width, SIZE);
        ASSERT_GE(height, SIZE);
        int const lastSectorX = (width - 1) / SIZE * SIZE;
        Vec2I const damaged{8, 8}, predicted{11, 11}, haloSpace{width - 1, 9};
        auto snapshot = std::make_shared<TileArrayUpdatePacket>();
        snapshot->min = {0, 0};
        ASSERT_TRUE(snapshot->array.set_size({SIZE, SIZE}, air));
        snapshot->array(damaged[0], damaged[1]) = solid;
        auto lastSector = std::make_shared<TileArrayUpdatePacket>();
        lastSector->min = {lastSectorX, 0};
        ASSERT_TRUE(lastSector->array.set_size(Vec2S(width - lastSectorX, SIZE), air));
        lastSector->array(width - 1 - lastSectorX, 10).backgroundHueShift = 41;
        ASSERT_TRUE(world->handle_incoming_packets({snapshot, lastSector}));

        auto parameters = (*materials)->material_damage_parameters(*dirt);
        ASSERT_TRUE(parameters) << parameters.error().what();
        auto const coefficient =
            parameters->get().damage_fraction({TileDamageType::Blockish, 1.0f});
        ASSERT_GT(coefficient, 0);
        TileDamageStatus status;
        status.damage(parameters->get(), {}, {TileDamageType::Blockish, 0.75f / coefficient});
        auto foregroundDamage =
            std::make_shared<TileDamageUpdatePacket>(damaged, TileLayer::Foreground, status);
        auto backgroundDamage =
            std::make_shared<TileDamageUpdatePacket>(damaged, TileLayer::Background, status);
        ASSERT_TRUE(world->handle_incoming_packets({foregroundDamage, backgroundDamage}));
        TileDamage const hit{TileDamageType::Blockish, 0.5f / coefficient};

        PlaceMaterial const placement{TileLayer::Foreground, *dirt, 53,
                                      TileCollisionOverride::Block};
        auto edit = world->apply_tile_modifications({{predicted, placement}}, true);
        ASSERT_TRUE(edit) << edit.error().what();
        ASSERT_TRUE(edit->empty());
        auto const insidePrediction = Vec2F(predicted) + Vec2F(0.625f, 0.625f);
        ASSERT_EQ(world->point_collision(insidePrediction), true);

        auto const hasHaloBlock = [&] {
            return world->collision_blocks_satisfy(RectI::with_size(haloSpace, {1, 1}),
                                                   [](CollisionBlock const& block)
                                                       -> std::expected<bool, StarException> {
                                                       return block.kind == CollisionKind::Block;
                                                   });
        };
        ASSERT_EQ(hasHaloBlock(), false);
        auto first = std::make_shared<TileArrayUpdatePacket>();
        first->min = damaged;
        ASSERT_TRUE(first->array.set_size({1, 1}, solid));
        first->array(0, 0).foregroundHueShift = 37;
        ASSERT_TRUE(world->handle_incoming_packets({first}));

        // A tile at wrapped x=0 generates geometry in the preceding sector's
        // already-warm, untouched output space.
        auto second = std::make_shared<TileArrayUpdatePacket>();
        second->min = {width, 10};
        ASSERT_TRUE(second->array.set_size({1, 1}, solid));
        ASSERT_TRUE(world->handle_incoming_packets({second}));
        EXPECT_EQ(world->material_hue_shift(damaged, TileLayer::Foreground), MaterialHue{37});
        EXPECT_EQ(world->material_hue_shift({width - 1, 10}, TileLayer::Background),
                  MaterialHue{41});
        EXPECT_EQ(world->material({0, 10}, TileLayer::Foreground), *dirt);
        for (auto layer : {TileLayer::Foreground, TileLayer::Background})
            EXPECT_EQ(world->damage_would_destroy(damaged, layer, hit), true);
        EXPECT_EQ(hasHaloBlock(), true);
        EXPECT_EQ(world->point_collision(insidePrediction), true);

        ASSERT_TRUE(world->handle_incoming_packets({snapshot}));
        EXPECT_EQ(world->material_hue_shift(damaged, TileLayer::Foreground), MaterialHue{0});
        EXPECT_EQ(world->material_hue_shift({width - 1, 10}, TileLayer::Background),
                  MaterialHue{41});
        for (auto layer : {TileLayer::Foreground, TileLayer::Background})
            EXPECT_EQ(world->damage_would_destroy(damaged, layer, hit), false);
        EXPECT_EQ(hasHaloBlock(), false);
        EXPECT_EQ(world->point_collision(insidePrediction), true);

        auto confirm = std::make_shared<TileArrayUpdatePacket>();
        confirm->min = predicted;
        ASSERT_TRUE(confirm->array.set_size({1, 1}, solid));
        confirm->array(0, 0).foregroundHueShift = 53;
        ASSERT_TRUE(world->handle_incoming_packets({confirm}));
        confirm->array(0, 0) = air;
        ASSERT_TRUE(world->handle_incoming_packets({confirm}));
        EXPECT_EQ(world->point_collision(insidePrediction), false);

        // The same canonical tile occurs twice. Both images must be applied in payload order.
        auto repeated = std::make_shared<TileArrayUpdatePacket>();
        repeated->min = {-1, 12};
        ASSERT_TRUE(repeated->array.set_size(Vec2S(width + 1, 1), air));
        repeated->array(0, 0) = solid;
        repeated->array(width, 0).backgroundHueShift = 77;
        ASSERT_TRUE(world->handle_incoming_packets({repeated}));
        EXPECT_EQ(world->material({width - 1, 12}, TileLayer::Foreground), EMPTY_MATERIAL_ID);
        EXPECT_EQ(world->material_hue_shift({width - 1, 12}, TileLayer::Background),
                  MaterialHue{77});
    });

const GameTestRegistration PREDICTION_LIQUID_UPDATE(
    "WorldClientTest", "LiquidPacketPreservesPredictedTerrain", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto universe = TestUniverse::create(root, {100, 100});
        ASSERT_TRUE(universe) << universe.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
        (*universe)->client()->main_player()->log().set_intro_complete(true);
        ASSERT_TRUE((*universe)->warp_player(InstanceWorldId("outpost")));
        auto world = (*universe)->world_client();
        ASSERT_TRUE(world);
        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        auto dirt = (*materials)->material_id("dirt");
        ASSERT_TRUE(dirt) << dirt.error().what();
        // A local packet batch gives us a known loaded neighborhood, independently
        // of the outpost layout. No network tick can acknowledge our pending edit.
        NetTile air;
        air.background = *dirt;
        air.foreground = EMPTY_MATERIAL_ID;
        air.collision = CollisionKind::None;
        air.dungeonId = NO_DUNGEON_ID;
        auto patch = std::make_shared<TileArrayUpdatePacket>();
        patch->min = {8, 8};
        ASSERT_TRUE(patch->array.set_size({7, 7}, air));
        ASSERT_TRUE(world->handle_incoming_packets({patch}));
        Vec2I const position(11, 11);
        auto change =
            world->apply_tile_modifications({{position,
                                              PlaceMaterial{TileLayer::Foreground, *dirt, 53,
                                                            TileCollisionOverride::Block}}},
                                            true);
        ASSERT_TRUE(change) << change.error().what();
        ASSERT_TRUE(change->empty());
        auto inside = Vec2F(position) + Vec2F(0.625f, 0.625f);
        auto cached = world->point_collision(inside);
        ASSERT_TRUE(cached) << cached.error().what();
        ASSERT_TRUE(*cached);

        auto liquid = std::make_shared<TileLiquidUpdatePacket>(position, air.liquid);
        auto neighbor = std::make_shared<TileUpdatePacket>();
        neighbor->position = position + Vec2I(1, 0);
        neighbor->tile = air;
        neighbor->tile.collision = CollisionKind::Platform;
        ASSERT_TRUE(world->handle_incoming_packets({liquid, neighbor}));
        auto rebuilt = world->point_collision(inside);
        ASSERT_TRUE(rebuilt) << rebuilt.error().what();
        EXPECT_TRUE(*rebuilt)
            << "Neighbor refresh lost a foreground prediction after an unrelated liquid packet";

        auto falling = (*materials)->material_id("redtoyblock");
        auto cascading = (*materials)->material_id("sand");
        ASSERT_TRUE(falling);
        ASSERT_TRUE(cascading);
        Vec2I const fallingPos(10, 11), cascadingPos(12, 11), invalidPos(11, 12);
        auto placements =
            world->apply_tile_modifications({{fallingPos,
                                              PlaceMaterial{TileLayer::Foreground, *falling, 63}},
                                             {cascadingPos,
                                              PlaceMaterial{TileLayer::Foreground, *cascading, 73}},
                                             {invalidPos, PlaceLiquid{1, 1.0f}}},
                                            true);
        ASSERT_TRUE(placements) << placements.error().what();
        ASSERT_TRUE(placements->empty());
        MaterialId missing = 0;
        while (is_real_material(missing) && (*materials)->is_valid_material_id(missing))
            ++missing;
        ASSERT_TRUE(is_real_material(missing));
        EXPECT_FALSE(
            world->apply_tile_modifications({{invalidPos,
                                              PlaceMaterial{TileLayer::Foreground, missing, 83}}},
                                            true));

        world->set_client_window(RectI::with_size({8, 8}, {7, 7}));
        WorldRenderData frame;
        auto rendered = world->render(frame, 0, std::nullopt, PresentationContext());
        ASSERT_TRUE(rendered) << rendered.error().what();
        auto predictedTile = [&](Vec2I pos) -> RenderTile const& {
            auto index = pos - frame.tileMinPosition;
            return frame.tiles(index[0], index[1]);
        };
        EXPECT_EQ(predictedTile(position).foreground, *dirt);
        EXPECT_EQ(predictedTile(position).foregroundHueShift, 53);
        for (auto pos : {fallingPos, cascadingPos}) {
            EXPECT_EQ(predictedTile(pos).foreground, STRUCTURE_MATERIAL_ID);
            EXPECT_EQ(predictedTile(pos).foregroundHueShift, air.foregroundHueShift);
        }
        EXPECT_EQ(predictedTile(invalidPos).foreground, EMPTY_MATERIAL_ID);
        EXPECT_EQ(predictedTile(invalidPos).liquidId, 1);
        EXPECT_EQ(predictedTile(invalidPos).liquidLevel, 255);
    });

const GameTestRegistration FAILED_TILE_EDIT_PREDICTION(
    "WorldClientTest", "FailedTileEditBatchRestoresPredictions", [](GameTest& fixture) {
        auto& root = fixture.root();
        auto universe = TestUniverse::create(root, {100, 100});
        ASSERT_TRUE(universe) << universe.error().what();
        auto close = make_scope_exit([&] { EXPECT_TRUE((*universe)->close()); });
        (*universe)->client()->main_player()->log().set_intro_complete(true);
        ASSERT_TRUE((*universe)->warp_player(InstanceWorldId("outpost")));
        auto world = (*universe)->world_client();
        ASSERT_TRUE(world);
        ASSERT_FALSE(world->is_headless());
        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        auto dirt = (*materials)->material_id("dirt");
        ASSERT_TRUE(dirt) << dirt.error().what();
        MaterialId missing = 0;
        while (is_real_material(missing) && (*materials)->is_valid_material_id(missing))
            ++missing;
        ASSERT_TRUE(is_real_material(missing));

        constexpr LiquidId WATER = 1;
        Vec2I const position(11, 11), earlierPos(10, 11), invalidPos(11, 12);
        NetTile air;
        air.background = *dirt;
        air.foreground = EMPTY_MATERIAL_ID;
        air.collision = CollisionKind::None;
        air.dungeonId = NO_DUNGEON_ID;
        auto patch = std::make_shared<TileArrayUpdatePacket>();
        patch->min = {8, 8};
        ASSERT_TRUE(patch->array.set_size({7, 7}, air));
        auto index = position - patch->min;
        patch->array(index[0], index[1]).liquid = {WATER, 255};
        ASSERT_TRUE(world->handle_incoming_packets({patch}));
        world->set_client_window(RectI::with_size(patch->min, {7, 7}));
        world->set_full_bright(true);

        // Remove the outgoing requests without acknowledging either one.
        auto collected = world->collect_liquid({position}, WATER);
        ASSERT_TRUE(collected && *collected);
        TileModificationList const earlier{{earlierPos, PlaceLiquid{WATER, 1.0f}}};
        auto prior = world->apply_tile_modifications(earlier, true);
        ASSERT_TRUE(prior) << prior.error().what();
        ASSERT_TRUE(prior->empty());
        (void)world->get_outgoing_packets();

        WorldRenderData frame;
        auto renderedTile = [&](Vec2I pos) -> RenderTile const& {
            auto local = pos - frame.tileMinPosition;
            return frame.tiles(local[0], local[1]);
        };
        auto rendered = world->render(frame, 0, std::nullopt, PresentationContext());
        ASSERT_TRUE(rendered) << rendered.error().what();
        ASSERT_EQ(renderedTile(position).liquidId, EMPTY_LIQUID_ID);
        ASSERT_EQ(renderedTile(position).liquidLevel, 0);
        ASSERT_EQ(world->liquid_level(position).liquid, WATER);

        auto inside = Vec2F(position) + Vec2F(0.625f, 0.625f);
        auto before = world->point_collision(inside);
        ASSERT_TRUE(before) << before.error().what();
        ASSERT_FALSE(*before);
        PlaceMaterial const terrain{TileLayer::Foreground, *dirt, 53, TileCollisionOverride::Block};
        PlaceMaterial const malformed{TileLayer::Foreground, missing, {}};
        TileModificationList const good{{position, PlaceLiquid{WATER, 0.25f}}, {position, terrain}};
        auto broken = good;
        broken.emplace_back(invalidPos, malformed);
        EXPECT_FALSE(world->apply_tile_modifications(broken, true));
        EXPECT_TRUE(world->get_outgoing_packets().empty());

        auto after = world->point_collision(inside);
        ASSERT_TRUE(after) << after.error().what();
        EXPECT_FALSE(*after);
        rendered = world->render(frame, 0, std::nullopt, PresentationContext());
        ASSERT_TRUE(rendered) << rendered.error().what();
        EXPECT_EQ(renderedTile(position).foreground, air.foreground);
        EXPECT_EQ(renderedTile(position).foregroundHueShift, air.foregroundHueShift);
        EXPECT_EQ(renderedTile(position).liquidId, EMPTY_LIQUID_ID);
        EXPECT_EQ(renderedTile(position).liquidLevel, 0);
        EXPECT_EQ(renderedTile(earlierPos).liquidId, WATER);
        EXPECT_EQ(renderedTile(earlierPos).liquidLevel, 255);

        auto duplicate = world->apply_tile_modifications(earlier, true);
        ASSERT_TRUE(duplicate) << duplicate.error().what();
        EXPECT_EQ(duplicate->size(), 1u);
        EXPECT_TRUE(world->get_outgoing_packets().empty());

        // Replacement preflight only looks up the material for background
        // eligibility. Fail there after queuing the valid foreground key.
        PlaceMaterial const malformedBackground{TileLayer::Background, missing, {}};
        EXPECT_FALSE(world->replace_tiles({{position, terrain}, {invalidPos, malformedBackground}},
                                          TileDamage{}, false));
        EXPECT_TRUE(world->get_outgoing_packets().empty());
        auto retried = world->apply_tile_modifications(good, true);
        ASSERT_TRUE(retried) << retried.error().what();
        ASSERT_TRUE(retried->empty());
        auto outgoing = world->get_outgoing_packets();
        ASSERT_EQ(outgoing.size(), 1u);
        auto packet = as<ModifyTileListPacket>(outgoing.front());
        ASSERT_TRUE(packet);
        ASSERT_EQ(packet->modifications.size(), 2u);
        EXPECT_TRUE(std::holds_alternative<PlaceLiquid>(packet->modifications[0].second));
        EXPECT_TRUE(std::holds_alternative<PlaceMaterial>(packet->modifications[1].second));
        auto collided = world->point_collision(inside);
        ASSERT_TRUE(collided) << collided.error().what();
        EXPECT_TRUE(*collided);
    });

}  // namespace
