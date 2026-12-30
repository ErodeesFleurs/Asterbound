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
import star.asset_path;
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
import star.liquids_database;
import star.wiring;
import star.set;
import star.world_geometry;
import star.item;
import star.item_database;
import star.material_item;
import star.liquid_item;
import star.object_item;
import star.preview_tile_tool;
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
import star.net_compatibility;
import star.net_element;
import star.item_descriptor;
import star.casting;
import star.entity;
import star.stagehand;
import star.net_packets;
import star.test_client_world;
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
import star.world_lua_bindings;
import star.movement_controller_lua_bindings;
import star.actor_movement_controller;
import star.movement_controller;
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

const GameTestRegistration REPLICA_BASELINES(
    "WorldClientTest", "BadReplicaFramesRetireOnlyTheirOwnBaseline", [](GameTest& fixture) {
        TestClientWorld scene(fixture.root());
        ASSERT_TRUE(scene.start());
        auto& world = *scene.world();
        auto source = Stagehand::create(fixture.root(), JsonObject{{"type", "wire-probe"}});
        ASSERT_TRUE(source);
        (*source)->set_position({32, 33});
        auto store = (*source)->net_store();
        auto baseline = (*source)->write_net_state();
        ASSERT_TRUE(store && baseline);
        (*source)->set_position({48, 52});
        auto delta = (*source)->write_net_state(baseline->second);
        ASSERT_TRUE(delta && delta->first.size() > 1);
        auto create = [&](EntityId id, ByteArray const& state) {
            return std::make_shared<EntityCreatePacket>(EntityType::Stagehand, *store, state, id);
        };
        auto badStore = DataStreamBuffer::serialize(Json(JsonObject{{"keepAlive", JsonArray{}}}));
        ASSERT_TRUE(badStore);
        auto truncated = baseline->first;
        truncated.remove_suffix(1);
        auto bad = std::make_shared<EntityCreatePacket>(EntityType::Stagehand, std::move(*badStore),
                                                        baseline->first, 71);
        auto victim = create(75, baseline->first);
        auto healthy = create(76, baseline->first);
        ASSERT_TRUE(world.handle_incoming_packets({bad, create(72, truncated), create(73, {}),
                                                   create(74, delta->first), victim, healthy}));
        for (EntityId id = 71; id <= 74; ++id)
            EXPECT_FALSE(world.entity(id));
        auto broken = world.entity(75);
        auto survivor = world.entity(76);
        ASSERT_TRUE(broken && survivor);
        EXPECT_EQ(broken->position(), Vec2F(32, 33));

        // Drop the terminator after both coordinates. The reader has applied
        // state by the time it discovers the truncation.
        auto updates = std::make_shared<EntityUpdateSetPacket>();
        updates->deltas[75] = delta->first;
        updates->deltas[75].remove_suffix(1);
        updates->deltas[76] = delta->first;
        ASSERT_TRUE(world.handle_incoming_packets({updates}));
        EXPECT_FALSE(world.entity(75));
        EXPECT_FALSE(broken->in_world());
        EXPECT_EQ(world.entity(76), survivor);
        EXPECT_EQ(survivor->position(), Vec2F(48, 52));

        auto stale = std::make_shared<EntityUpdateSetPacket>();
        stale->deltas[75] = delta->first;
        ASSERT_TRUE(world.handle_incoming_packets(
            {stale, std::make_shared<EntityDestroyPacket>(75, truncated, true)}));
        EXPECT_FALSE(world.entity(75));
        ASSERT_TRUE(world.handle_incoming_packets({victim, stale}));
        auto rebuilt = world.entity(75);
        ASSERT_TRUE(rebuilt && rebuilt != broken);
        EXPECT_EQ(rebuilt->position(), Vec2F(48, 52));

        // A malformed last state cannot safely drive death callbacks.
        ASSERT_TRUE(world.handle_incoming_packets(
            {std::make_shared<EntityDestroyPacket>(75, truncated, true),
             create(71, baseline->first)}));
        EXPECT_FALSE(world.entity(75));
        EXPECT_FALSE(rebuilt->in_world());
        EXPECT_TRUE(world.entity(71));
        EXPECT_TRUE(survivor->in_world());

        // A group index outside the agreed schema is a synchronization
        // failure, not a missing asset or truncated field.
        DataStreamBuffer invalid;
        ASSERT_TRUE(invalid.write(false));
        ASSERT_TRUE(invalid.write_vlq_u(4));
        auto mismatch = std::make_shared<EntityUpdateSetPacket>();
        mismatch->deltas[76] = invalid.take_data();
        auto failed = world.handle_incoming_packets({mismatch});
        ASSERT_FALSE(failed);
        EXPECT_TRUE(failed.error().is<IOException>());
        ASSERT_TRUE(failed.error().diagnostic_summary()->entity);
        EXPECT_EQ(failed.error().diagnostic_summary()->entity->id, 76);
    });

const GameTestRegistration LUA_MOVEMENT_PRESENTATION(
    "WorldClientTest", "LuaPositionSamplesOnlyTheScopedPlayerFrame", [](GameTest& fixture) {
        TestClientWorld scene(fixture.root());
        ASSERT_TRUE(scene.start());
        auto const& world = scene.world();
        auto player = as<Player>(world->entity(scene.player().entity_id()));
        ASSERT_TRUE(player);
        auto& controller = player->movement_controller();
        auto callbacks = lua_bindings::make_movement_controller_callbacks(controller);
        ASSERT_TRUE(callbacks);
        auto engine = LuaEngine::create();
        ASSERT_TRUE(engine);
        auto context = (*engine)->create_context();
        ASSERT_TRUE(context);
        ASSERT_TRUE(context->set_callbacks("mcontroller", *callbacks));
        ASSERT_TRUE(world->update(1.f / 60));
        ASSERT_TRUE(world->update(1.f / 60));
        controller.translate({1, 0});
        WorldFrameView view{.presentation = PresentationContext(.5f)};
        auto offset = world->sample_entity(*player, view.presentation).offset;
        ASSERT_NE(offset[0], 0);
        auto logical = controller.x_position();
        {
            lua_bindings::RenderFrameScope frame(view, world, player);
            EXPECT_EQ(context->eval<float>("mcontroller.position()[1]"), logical + offset[0]);
            EXPECT_EQ(context->eval<float>("mcontroller.xPosition()"), logical);
        }
        EXPECT_EQ(context->eval<float>("mcontroller.position()[1]"), logical);
    });

const GameTestRegistration MASTER_PACKET_AUTHORITY(
    "WorldClientTest", "ReplicaPacketsCannotReplaceUpdateOrRetireLocalMaster",
    [](GameTest& fixture) {
        TestClientWorld scene(fixture.root());
        ASSERT_TRUE(scene.start());
        auto& world = *scene.world();
        auto const id = scene.player().entity_id();
        auto player = world.entity(id);
        ASSERT_TRUE(player && player->is_master());
        auto source = Stagehand::create(fixture.root(), JsonObject{{"type", "wire-probe"}});
        ASSERT_TRUE(source);
        auto store = (*source)->net_store();
        auto state = (*source)->write_net_state();
        ASSERT_TRUE(store && state);
        auto create = std::make_shared<EntityCreatePacket>(EntityType::Stagehand, std::move(*store),
                                                           std::move(state->first), id);
        auto unsupported = std::make_shared<EntityCreatePacket>(static_cast<EntityType>(255),
                                                                ByteArray{}, ByteArray{}, 77);
        EXPECT_FALSE(world.handle_incoming_packets({unsupported}));
        EXPECT_FALSE(world.entity(77));
        auto update = std::make_shared<EntityUpdateSetPacket>(MIN_CLIENT_CONNECTION_ID);
        update->deltas[id] = ByteArray{};
        auto destroy = std::make_shared<EntityDestroyPacket>(id, ByteArray{}, false);
        for (auto const& packet : std::array<std::shared_ptr<Packet>, 3>{create, update, destroy}) {
            auto rejected = world.handle_incoming_packets({packet});
            ASSERT_FALSE(rejected);
            EXPECT_TRUE(rejected.error().is<WorldClientException>());
            ASSERT_EQ(world.entity(id), player);
            EXPECT_TRUE(player->is_master());
        }
    });

const GameTestRegistration REPLICA_WARNING_FAILURE(
    "WorldClientTest", "BadReplicaRetiresEvenWhenDiagnosticDeliveryFails", [](GameTest& fixture) {
        struct BrokenSink final : LogSink {
            std::expected<void, StarException> log(std::string_view message, LogLevel) override {
                if (message.contains("stagehand #1378 (Slave)") && message.contains("readNetState"))
                    return std::unexpected(IOException("replica warning sink failed"));
                return {};
            }
        };
        TestClientWorld scene(fixture.root());
        ASSERT_TRUE(scene.start());
        auto& world = *scene.world();
        auto source = Stagehand::create(fixture.root(), JsonObject{{"type", "warning-probe"}});
        ASSERT_TRUE(source);
        auto store = (*source)->net_store();
        auto state = (*source)->write_net_state();
        ASSERT_TRUE(store && state && state->first.size() > 1);
        ASSERT_TRUE(world.handle_incoming_packets(
            {std::make_shared<EntityCreatePacket>(EntityType::Stagehand, std::move(*store),
                                                  state->first, 1378)}));
        auto replica = world.entity(1378);
        ASSERT_TRUE(replica);
        auto sink = std::make_shared<BrokenSink>();
        sink->set_level(LogLevel::Warn);
        auto& logger = fixture.root().logger();
        logger.add_sink(sink);
        auto removeSink = make_scope_exit([&] { logger.remove_sink(sink); });
        auto updates = std::make_shared<EntityUpdateSetPacket>();
        state->first.remove_suffix(1);
        updates->deltas[1378] = std::move(state->first);
        auto failed = world.handle_incoming_packets({updates});
        ASSERT_FALSE(failed);
        EXPECT_TRUE(failed.error().has_related_error());
        EXPECT_TRUE(
            std::string_view(failed.error().what()).contains("replica warning sink failed"));
        EXPECT_FALSE(world.entity(1378));
        EXPECT_FALSE(replica->in_world());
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

        // These pass relay validation and fail during native Player dispatch.
        String const malformed[] = {"recordEvent", "addCollectable"};
        constexpr auto REJECTIONS = std::size(invalid) + std::size(malformed);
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
                                             for (auto const& message : malformed) {
                                                 if (auto result = send(message, {}); !result)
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
        ASSERT_EQ(fromServer.size(), REJECTIONS + 3);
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
        for (std::size_t i = std::size(invalid); i < REJECTIONS; ++i) {
            auto reason = fromServer[i].error();
            ASSERT_TRUE(reason && *reason);
            EXPECT_EQ(**reason, "Entity message handling failed");
        }
        auto unhandled = fromServer[REJECTIONS].error();
        ASSERT_TRUE(unhandled && *unhandled);
        EXPECT_EQ(**unhandled, "Message not handled by entity");
        auto radioResponse = fromServer[REJECTIONS + 1].result();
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
        for (auto const& message : malformed) {
            auto rejected = world->send_entity_message(player->entity_id(), message, {});
            ASSERT_TRUE(rejected);
            EXPECT_EQ(rejected->failed(), true);
        }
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

const GameTestRegistration DEATH_DROP_WORLD(
    "WorldClientTest", "DeathDropPolicyDefersInvalidTypesAndDropsOnlySelectedItems",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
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

const GameTestRegistration DEFERRED_EQUIPMENT_DIAGNOSTIC(
    "WorldClientTest", "LateImageErrorReportsSubmittedPlayerSlotAndLayerAfterDespawn",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto settings = isolation_settings(fixture.root_settings(), *directory, "render-source");
        ASSERT_TRUE(settings);
        settings->assetsSettings.missingImage = {};
        auto root = Root::create(std::move(*settings));
        ASSERT_TRUE(root) << root.error().what();
        AssetPath helmet;
        EntityId id = NULL_ENTITY_ID;
        constexpr auto LAYER = RENDER_LAYER_FOREGROUND_ENTITY + 3;
        {
            TestClientWorld scene(**root);
            auto started = scene.start();
            ASSERT_TRUE(started) << started.error().what();
            auto& player = scene.player();
            id = player.entity_id();
            ASSERT_NE(id, NULL_ENTITY_ID);
            ASSERT_TRUE(player.set_name("private-player-name"));
            auto items = (*root)->content().get<ItemDatabase>();
            ASSERT_TRUE(items);
            // Icon normalization reads pixels during item construction. Keep
            // the bad directive exclusive to the deferred worn sprite.
            auto descriptor =
                ItemDescriptor::create("apextier1head", 1,
                                       JsonObject{{"inventoryIcon", JsonArray{}},
                                                  {"directives",
                                                   "?replace;010=373737;110=1c1d1c.2"}});
            ASSERT_TRUE(descriptor);
            auto item = (*items)->item(*descriptor, {}, {}, false);
            ASSERT_TRUE(item) << item.error().what();
            ASSERT_TRUE(*item);
            ASSERT_EQ(player.inventory()->set_item(EquipmentSlot::HeadCosmetic, *item), true);
            ASSERT_TRUE(player.refresh_armor());
            ASSERT_TRUE(player.refresh_humanoid());
            ASSERT_TRUE(player.set_render_layer(LAYER));
            auto& world = *scene.world();
            world.set_client_window({60, 60, 70, 70});
            world.set_full_bright(true);
            WorldRenderData frame;
            auto rendered = world.render(frame, 0, std::nullopt, PresentationContext{});
            ASSERT_TRUE(rendered) << rendered.error().what();
            for (auto const& entity : frame.entityDrawables)
                for (auto const& [layer, drawables] : entity.layers)
                    for (auto const& drawable : drawables) {
                        if (!drawable.is_image())
                            continue;
                        auto const& path = drawable.image_part().image;
                        if (!AssetPath::join(path).utf8().contains("1c1d1c.2"))
                            continue;
                        EXPECT_EQ(layer, LAYER);
                        helmet = path;
                    }
            ASSERT_FALSE(helmet.basePath.empty());
        }
        auto assets = (*root)->assets();
        ASSERT_TRUE(assets);
        auto failed = (*assets)->image(helmet);
        ASSERT_FALSE(failed);
        auto const& summary = *failed.error().diagnostic_summary();
        ASSERT_TRUE(summary.render);
        EXPECT_EQ(summary.render->id, id);
        EXPECT_EQ(summary.render->type, "player");
        EXPECT_EQ(summary.render->mode, "Master");
        EXPECT_EQ(summary.render->layer, LAYER);
        EXPECT_EQ(summary.render->layerName, "ForegroundEntity");
        EXPECT_EQ(summary.render->slot, "headCosmetic");
        EXPECT_EQ(summary.render->item, "apextier1head");
        auto text = exception_summary(failed.error());
        EXPECT_TRUE(text.contains("Invalid hex digit"));
        EXPECT_TRUE(text.contains("Equipment slot: headCosmetic (apextier1head)"));
        EXPECT_FALSE(text.contains("private-player-name"));
        auto plain = (*assets)->try_image(AssetPath::join(helmet));
        ASSERT_FALSE(plain);
        EXPECT_FALSE(plain.error().diagnostic_summary()->render);
    });

const GameTestRegistration HIGHLIGHT_SETTINGS_ASSET_INVALIDATION(
    "WorldClientTest", "HighlightSettingsFollowAssetInvalidationAndLiveOption",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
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

        TestClientWorld scene(root);
        auto started = scene.start();
        ASSERT_TRUE(started) << started.error().what();
        auto& world = *scene.world();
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
        scene.player().aim(Vec2F(target) + Vec2F::filled(0.5f));
        auto aimed = scene.player().best_interaction_entity(false);
        ASSERT_TRUE(aimed && *aimed);
        ASSERT_EQ((*aimed)->entity_id(), (*object)->entity_id());
        ASSERT_TRUE((*object)->eval_script("object.setInteractive(false)"));
        auto disabled = scene.player().best_interaction_entity(false);
        ASSERT_TRUE(disabled && !*disabled);
        ASSERT_TRUE((*object)->eval_script("object.setInteractive(true)"));
        auto restored = scene.player().best_interaction_entity(false);
        ASSERT_TRUE(restored && *restored);
        EXPECT_EQ((*restored)->entity_id(), (*object)->entity_id());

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

const GameTestRegistration WORLD_BUILD_PERMISSION(
    "WorldClientTest", "WorldPermissionsAdminBypassesBuildButNotDungeonProtection",
    [](GameTest& fixture) {
        TestClientWorld scene(fixture.root());
        auto started = scene.start();
        ASSERT_TRUE(started) << started.error().what();
        auto& world = *scene.world();
        Vec2I const target{64, 64};
        auto deny = std::make_shared<WorldPermissionsUpdate>(WorldPermissionType::Build, false);
        ASSERT_TRUE(world.handle_incoming_packets({deny}));
        EXPECT_FALSE(world.is_tile_protected(target));
        scene.player().set_admin(false);
        EXPECT_TRUE(world.is_tile_protected(target));
        scene.player().set_admin(true);
        auto protect = std::make_shared<UpdateTileProtectionPacket>(world.dungeon_id(target), true);
        ASSERT_TRUE(world.handle_incoming_packets({protect}));
        EXPECT_TRUE(world.is_tile_protected(target));
    });

const GameTestRegistration DENIED_WORLD_EDITS(
    "WorldClientTest", "WorldPermissionsRejectEditsWithoutPredictionOrItemRequests",
    [](GameTest& fixture) {
        TestClientWorld scene(fixture.root());
        ASSERT_TRUE(scene.start());
        auto& world = *scene.world();
        scene.player().set_admin(false);
        auto materials = fixture.root().content().get<MaterialDatabase>();
        auto objects = fixture.root().content().get<ObjectDatabase>();
        ASSERT_TRUE(materials && objects);
        auto dirt = (*materials)->material_id("dirt");
        ASSERT_TRUE(dirt);
        constexpr LiquidId WATER = 1;
        Vec2I const target{66, 64}, neighbor{67, 64};
        NetTile air;
        air.foreground = EMPTY_MATERIAL_ID;
        air.background = *dirt;
        air.collision = CollisionKind::None;
        auto patch = std::make_shared<TileArrayUpdatePacket>();
        patch->min = {63, 61};
        ASSERT_TRUE(patch->array.set_size({7, 7}, air));
        patch->array(4, 3).liquid = {WATER, 255};
        auto deny = std::make_shared<WorldPermissionsUpdate>(WorldPermissionType::Build, false);
        ASSERT_TRUE(world.handle_incoming_packets({patch, deny}));
        (void)world.get_outgoing_packets();

        PlaceMaterial const placement{TileLayer::Foreground, *dirt, 0,
                                      TileCollisionOverride::Block};
        TileModificationList const edits{{target, placement}, {neighbor, PlaceLiquid{WATER, 1.0f}}};
        auto valid = world.valid_tile_modifications(edits, true);
        ASSERT_TRUE(valid && valid->empty());
        auto failures = world.apply_tile_modifications(edits, true);
        ASSERT_TRUE(failures);
        EXPECT_EQ(failures->size(), edits.size());
        TileDamage const hit{TileDamageType::Blockish, 1.0f};
        auto rejected = world.replace_tiles({{target, placement}}, hit, true);
        ASSERT_TRUE(rejected);
        EXPECT_EQ(rejected->size(), 1u);
        EXPECT_EQ(world.damage_tiles({target}, TileLayer::Background, scene.player().position(),
                                     hit),
                  TileDamageResult::None);
        EXPECT_EQ(world.collect_liquid({neighbor}, WATER), false);
        world.wire(target, 0, neighbor, 1);
        world.disconnect_all_wires(target, {WireDirection::Output, 0});
        ASSERT_TRUE(world.set_property("deniedEdit", 42));
        world.set_template(JsonObject{});
        auto object = (*objects)->create_object("woodenchest");
        ASSERT_TRUE(object);
        ASSERT_TRUE((*object)->set_tile_position(target));
        EXPECT_FALSE(world.add_entity(*object));
        EXPECT_FALSE((*object)->in_world());
        EXPECT_EQ(world.point_collision(center_of_tile(target)), false);
        EXPECT_FALSE(world.main_player_handoff_pending());
        EXPECT_TRUE(world.get_outgoing_packets().empty());

        auto allow = std::make_shared<WorldPermissionsUpdate>(WorldPermissionType::Build, true);
        ASSERT_TRUE(world.handle_incoming_packets({allow}));
        world.wire(target, 0, neighbor, 1);
        world.disconnect_all_wires(target, {WireDirection::Output, 0});
        auto packets = world.get_outgoing_packets();
        ASSERT_EQ(packets.size(), 2u);
        EXPECT_TRUE(is<ConnectWirePacket>(packets[0]));
        EXPECT_TRUE(is<DisconnectAllWiresPacket>(packets[1]));
        EXPECT_EQ(world.collect_liquid({neighbor}, WATER), true);
        EXPECT_TRUE(world.main_player_handoff_pending());
    });

const GameTestRegistration WORLD_PERMISSION_PLACEMENT(
    "WorldClientTest", "WorldPermissionsPreserveStacksAndRefundInFlightPlacements",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        TestClientWorld scene(root);
        ASSERT_TRUE(scene.start());
        auto& player = scene.player();
        auto& world = *scene.world();
        player.set_admin(false);
        auto items = root.content().get<ItemDatabase>();
        auto materials = root.content().get<MaterialDatabase>();
        auto liquids = root.content().get<LiquidsDatabase>();
        ASSERT_TRUE(items && materials && liquids);
        auto dirt = (*materials)->material_id("dirt");
        auto water = (*liquids)->liquid_id("water");
        ASSERT_TRUE(dirt && water);
        auto liquid = (*liquids)->liquid_settings(*water);
        ASSERT_TRUE(liquid && liquid->get().itemDrop);
        auto material = (*materials)->material_item_drop(*dirt);
        ASSERT_TRUE(material && *material);
        Vec2I const target{67, 65};
        NetTile air;
        air.foreground = EMPTY_MATERIAL_ID;
        air.background = *dirt;
        air.collision = CollisionKind::None;
        auto patch = std::make_shared<TileArrayUpdatePacket>();
        patch->min = {63, 61};
        ASSERT_TRUE(patch->array.set_size({9, 9}, air));
        ASSERT_TRUE(world.handle_incoming_packets({patch}));
        (void)world.get_outgoing_packets();
        player.aim(center_of_tile(target));
        ASSERT_EQ(player.in_tool_range(), true);

        auto deny = std::make_shared<WorldPermissionsUpdate>(WorldPermissionType::Build, false);
        auto allow = std::make_shared<WorldPermissionsUpdate>(WorldPermissionType::Build, true);
        auto checkTile = [&](auto const& item) {
            ASSERT_TRUE(item);
            ASSERT_TRUE(item->init(player, ToolHand::Primary));
            auto uninit = make_scope_exit([&] { EXPECT_TRUE(item->uninit()); });
            auto descriptor = item->descriptor();
            auto before = player.has_count_of_item(descriptor, true);
            ASSERT_TRUE(world.handle_incoming_packets({deny}));
            EXPECT_EQ(item->can_place(true), false);
            auto preview = item->preview_tiles(true);
            ASSERT_TRUE(preview && preview->empty());
            ASSERT_TRUE(item->fire(FireMode::Primary, true, true));
            EXPECT_EQ(item->count(), 1u);
            EXPECT_TRUE(item->ready());
            EXPECT_TRUE(world.get_outgoing_packets().empty());

            ASSERT_TRUE(world.handle_incoming_packets({allow}));
            ASSERT_EQ(item->can_place(true), true);
            ASSERT_TRUE(item->fire(FireMode::Primary, true, true));
            ASSERT_EQ(item->count(), 0u);
            auto packets = world.get_outgoing_packets();
            ASSERT_EQ(packets.size(), 1u);
            auto submitted = as<ModifyTileListPacket>(packets.front());
            ASSERT_TRUE(submitted);
            ASSERT_EQ(submitted->modifications.size(), 1u);
            auto rejection = std::make_shared<TileModificationFailurePacket>(
                std::move(submitted->modifications));
            // The debit preceded revocation. Even a repeated failure refunds only once.
            ASSERT_TRUE(world.handle_incoming_packets({deny, rejection, rejection}));
            EXPECT_EQ(player.has_count_of_item(descriptor, true), before + 1);
            EXPECT_EQ(world.point_collision(center_of_tile(target)), false);
        };
        auto block = (*items)->item(material->singular());
        auto bucket = (*items)->item(liquid->get().itemDrop.singular());
        ASSERT_TRUE(block && bucket);
        checkTile(as<MaterialItem>(*block));
        checkTile(as<LiquidItem>(*bucket));

        auto torch = ItemDescriptor::create("torch");
        ASSERT_TRUE(torch);
        auto created = (*items)->item(*torch);
        ASSERT_TRUE(created);
        auto object = as<ObjectItem>(*created);
        ASSERT_TRUE(object);
        ASSERT_TRUE(object->init(player, ToolHand::Primary));
        auto uninit = make_scope_exit([&] { EXPECT_TRUE(object->uninit()); });
        ASSERT_TRUE(world.handle_incoming_packets({deny}));
        EXPECT_EQ(object->can_place(false), false);
        EXPECT_EQ(object->place_in_world(FireMode::Primary, false), false);
        EXPECT_EQ(object->count(), 1u);
        EXPECT_TRUE(world.get_outgoing_packets().empty());
        ASSERT_TRUE(world.handle_incoming_packets({allow}));
        ASSERT_EQ(object->place_in_world(FireMode::Primary, false), true);
        EXPECT_EQ(object->count(), 0u);
        auto packets = world.get_outgoing_packets();
        ASSERT_EQ(packets.size(), 1u);
        EXPECT_TRUE(is<SpawnEntityPacket>(packets.front()));
    });

const GameTestRegistration TILE_ARRAY_PATCH_AND_RESEND(
    "WorldClientTest", "TileArrayPatchesPreserveOtherCellsAndFullResendResetsDamage",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        TestClientWorld scene(root);
        auto started = scene.start();
        ASSERT_TRUE(started) << started.error().what();
        auto const& world = scene.world();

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
        TestClientWorld scene(root);
        auto started = scene.start();
        ASSERT_TRUE(started) << started.error().what();
        auto const& world = scene.world();
        auto materials = root.content().get<MaterialDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        auto dirt = (*materials)->material_id("dirt");
        ASSERT_TRUE(dirt) << dirt.error().what();
        // Only explicit packet replies can acknowledge this pending edit.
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
        auto overflow = world->render(frame, std::numeric_limits<unsigned>::max(), std::nullopt,
                                      PresentationContext());
        ASSERT_FALSE(overflow);
        EXPECT_TRUE(std::string_view(overflow.error().what()).contains("tile coordinate range"));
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
        TestClientWorld scene(root);
        auto started = scene.start();
        ASSERT_TRUE(started) << started.error().what();
        auto const& world = scene.world();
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
