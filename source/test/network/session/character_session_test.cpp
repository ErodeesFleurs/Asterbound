#include "gtest/gtest.h"

import std;
import star.algorithm;
import star.casting;
import star.client_context;
import star.collision_block;
import star.entity;
import star.file;
import star.format;
import star.game_test;
import star.game_types;
import star.humanoid;
import star.item;
import star.item_database;
import star.item_descriptor;
import star.item_drop;
import star.json;
import star.liquids_database;
import star.logging;
import star.lua;
import star.lua_root;
import star.map;
import star.material_database;
import star.net_packet_socket;
import star.networked_animator;
import star.player;
import star.player_factory;
import star.player_inventory;
import star.player_log;
import star.player_storage;
import star.player_types;
import star.rect;
import star.root;
import star.rpc_promise;
import star.string;
import star.test_universe;
import star.tile_modification;
import star.universe_client;
import star.universe_client_lua_bindings;
import star.universe_connection;
import star.universe_server;
import star.uuid;
import star.vector;
import star.versioning_database;
import star.warping;
import star.world;
import star.world_client;
import star.world_client_state;
import star.world_tiles;
import star.world_server;

using namespace Star;

namespace {
using Operation = UniverseClient::CharacterOperation;

// Tick the actual client while the loopback server and its world thread run.
template <typename Predicate>
std::expected<void, StarException> update_until(TestUniverse& universe, char const* observation,
                                                Predicate ready,
                                                std::chrono::seconds timeout = std::chrono::seconds(15)) {
    auto const deadline = std::chrono::steady_clock::now() + timeout;
    for (;;) {
        std::expected<bool, StarException> reached = ready();
        if (!reached)
            return std::unexpected(std::move(reached.error()));
        if (*reached)
            return {};
        if (!universe.client()->is_connected())
            return std::unexpected(
                StarException(Star::format("Disconnected while waiting for {}", observation)));
        if (std::chrono::steady_clock::now() >= deadline)
            return std::unexpected(
                StarException(Star::format("Timed out waiting for {}", observation)));
        if (auto tick = universe.update(); !tick)
            return tick;
    }
}

std::expected<void, StarException> warp_to(TestUniverse& universe, WorldId const& destination) {
    auto const& client = universe.client();
    // The receive path releases the teleport-in animation only after a warp
    // result. Waiting for that animation and the destination observes both.
    if (auto sent = client->warp_player(WarpToWorld(destination), true); !sent)
        return sent;
    return update_until(
        universe, "the focused player at the warp destination",
        [&] {
            auto player = client->main_player();
            return universe.current_player_world() == destination && player && player->in_world() &&
                   !player->is_teleporting();
        },
        TestUniverse::WORLD_ENTRY_TIMEOUT);
}

struct CharacterSession {
    std::unique_ptr<TestUniverse> universe;

    ~CharacterSession() {
        if (universe) {
            auto closed = universe->close();
            EXPECT_TRUE(closed) << closed.error().what();
        }
    }

    std::expected<void, StarException> start(Root& root) {
        auto created = TestUniverse::create(root, {100, 100});
        if (!created)
            return std::unexpected(std::move(created.error()));
        universe = std::move(*created);
        universe->client()->main_player()->log().set_intro_complete(true);
        auto const ship = ClientShipWorldId(universe->client()->client_context()->player_uuid());
        // Login can already target the ship. Do not queue a second warp before
        // the initial server-selected world is known.
        if (auto arrived = update_until(
                *universe, "the initial login world",
                [&] {
                    auto player = universe->client()->main_player();
                    return player && player->in_world() && !player->is_teleporting() &&
                           !std::holds_alternative<std::monostate>(universe->current_player_world());
                },
                TestUniverse::WORLD_ENTRY_TIMEOUT);
            !arrived)
            return arrived;
        if (universe->current_player_world() == WorldId(ship))
            return {};
        return warp_to(*universe, ship);
    }
};

std::expected<Uuid, StarException> save_character(UniverseClient& client, String const& name) {
    auto uuid = Uuid(client.root().random());
    auto disk = client.main_player()->disk_store().and_then(
        [&](Json const& data) { return data.set("uuid", uuid.hex()); });
    if (!disk)
        return std::unexpected(std::move(disk.error()));
    auto factory = client.root().content().get<PlayerFactory>();
    if (!factory)
        return std::unexpected(std::move(factory.error()));
    auto player = (*factory)->disk_load_player(*disk);
    if (!player)
        return std::unexpected(std::move(player.error()));
    if (auto named = (*player)->set_name(name); !named)
        return std::unexpected(std::move(named.error()));
    if (auto saved = client.player_storage()->save_player(**player); !saved)
        return std::unexpected(std::move(saved.error()));
    return uuid;
}

std::shared_ptr<Player> secondary(UniverseClient const& client, Uuid const& uuid) {
    for (auto const& player : client.secondary_players())
        if (player->uuid() == uuid)
            return player;
    return {};
}

std::expected<Json, StarException> completed(RpcPromise<Json> const& promise) {
    auto reply = promise.poll_result();
    if (!reply)
        return std::unexpected(std::move(reply.error()));
    if (!*reply)
        return std::unexpected(StarException("Character request has not finished"));
    if (!**reply)
        return std::unexpected(StarException((**reply).error().utf8()));
    return std::move(***reply);
}

std::expected<Json, StarException> run_request(TestUniverse& universe, Operation operation,
                                               Uuid const& uuid) {
    auto promise = universe.client()->request_character(operation, uuid);
    if (auto settled =
            update_until(universe, "the character request", [&] { return promise.finished(); });
        !settled)
        return std::unexpected(std::move(settled.error()));
    return completed(promise);
}

template <typename Predicate>
std::expected<void, StarException> wait_for_server(TestUniverse& universe, char const* observation,
                                                   Predicate matches) {
    auto connection = universe.client()->client_context()->connection_id();
    return update_until(universe, observation, [&]() -> std::expected<bool, StarException> {
        bool matched = false;
        auto executed =
            universe.server()->execute_for_client(connection,
                                                  [&](WorldServer& world,
                                                      std::shared_ptr<Player> focused)
                                                      -> std::expected<void, StarException> {
                                                      matched = matches(world, *focused);
                                                      return {};
                                                  });
        if (!executed)
            return std::unexpected(std::move(executed.error()));
        return *executed && matched;
    });
}

bool has_server_replica(WorldServer& world, EntityId entity, Uuid const& uuid) {
    auto replica = as<Player>(world.entity(entity));
    return replica && replica->is_slave() && replica->uuid() == uuid;
}

std::expected<String, StarException> saved_marker(TestUniverse const& universe, Uuid const& id) {
    auto directory = File::relative_to(universe.storage_directory(), "player");
    return VersionedJson::read_file(File::relative_to(directory, id.hex() + ".player"))
        .and_then([](VersionedJson const& save) { return save.content.get("genericProperties"); })
        .and_then([](Json const& properties) {
            return properties.get<String>("characterSessionMarker", "");
        });
}

void expect_no_saved_character(TestUniverse const& universe, Uuid const& uuid) {
    auto storage = universe.client()->player_storage();
    EXPECT_FALSE(storage->player_snapshot(uuid));
    auto playerDir = File::relative_to(universe.storage_directory(), "player");
    auto files = File::directory_entries(playerDir);
    ASSERT_TRUE(files) << files.error().what();
    auto hex = uuid.hex();
    for (auto const& entry : *files)
        EXPECT_FALSE(entry.first.utf8().starts_with(hex.utf8())) << entry.first.utf8();
}

const GameTestRegistration CREATE_TEMPORARY(
    "CharacterSession", "CreateTemporaryReplicatesAndDiscardsWithoutSaving", [](GameTest& fixture) {
        CharacterSession session;
        auto started = session.start(fixture.root());
        ASSERT_TRUE(started) << started.error().what();
        auto& universe = *session.universe;
        auto client = universe.client();
        auto original = client->main_player();
        auto originalUuid = client->client_context()->player_uuid();
        auto savedCount = client->player_storage()->player_count();
        auto identity = original->identity().to_json();
        ASSERT_TRUE(identity) << identity.error().what();
        auto item =
            ItemDescriptor::create("bandage", 3, JsonObject{{"characterSessionOriginal", true}});
        ASSERT_TRUE(item) << item.error().what();
        ASSERT_TRUE(original->give_item(*item));
        ASSERT_TRUE(original->has_item(*item, true));
        original->set_generic_property("characterSessionMarker", "original only");

        auto lua = LuaRoot::create(fixture.root());
        ASSERT_TRUE(lua) << lua.error().what();
        auto context = (*lua)->create_context(StringList{});
        ASSERT_TRUE(context) << context.error().what();
        auto callbacks = lua_bindings::make_client_character_callbacks(*client);
        ASSERT_TRUE(callbacks) << callbacks.error().what();
        ASSERT_TRUE(context->set_callbacks("client", *callbacks));
        ASSERT_TRUE(context->set_path("appearance", *identity));
        ASSERT_TRUE(context->set_path("originalUuid", originalUuid.hex()));
        auto queued = context->eval<bool>(R"lua(
    assert(not pcall(client.createCharacter, {identity = "human"}))
    assert(not pcall(client.createCharacter, {identity = appearance, properties = true}))
    assert(not pcall(client.createCharacter, {identity = appearance, scriptContexts = "all"}))
    assert(not pcall(client.createCharacter, {identity = appearance, scriptContexts = {actor = false}}))
    first = client.createCharacter({identity = appearance, properties = {characterSessionRole = {enabled = true}}})
    second = client.createCharacter({identity = appearance,
      scriptContexts = {actor = "/scripts/asterbound/player/player.lua"}})
    return first:status() == "pending" and second:status() == "pending"
  )lua");
        ASSERT_EQ(queued, true) << (queued ? "Creates must be queued" : queued.error().what());
        EXPECT_TRUE(client->secondary_players().empty());
        auto settled = update_until(universe, "the temporary character creation promises", [&] {
            return context->eval<bool>("return first:finished() and second:finished()");
        });
        ASSERT_TRUE(settled) << settled.error().what();
        ASSERT_EQ(context->eval<bool>(R"lua(
    local a, b = first:result(), second:result()
    assert(a.temporary and b.temporary and a.loaded and a.inWorld and not a.controlled)
    assert(a.uuid ~= b.uuid and a.uuid ~= originalUuid and b.uuid ~= originalUuid)
    function state(uuid)
      for _, row in ipairs(client.characters()) do
        if row.uuid == uuid then return row end
      end
    end
    assert(state(originalUuid).temporary == false)
    assert(state(a.uuid).name == appearance.name and state(a.uuid).species == appearance.species)
    return state(a.uuid).temporary and state(a.uuid).entityId == a.entityId and state(b.uuid).temporary
  )lua"),
                  true);
        auto id =
            context->eval<String>("return first:result().uuid").and_then([](String const& hex) {
                return Uuid::from_hex(hex.utf8());
            });
        ASSERT_TRUE(id) << id.error().what();
        auto temporary = secondary(*client, *id);
        ASSERT_TRUE(temporary);
        EXPECT_TRUE(temporary->is_master());
        EXPECT_TRUE(temporary->is_temporary());
        EXPECT_FALSE(temporary->has_item(*item, true));
        EXPECT_FALSE(temporary->log().intro_complete());
        EXPECT_TRUE(temporary->get_generic_property("characterSessionMarker").is_null());
        EXPECT_EQ(temporary->get_generic_property("characterSessionRole").get<bool>("enabled"),
                  true);
        auto createdIdentity = temporary->identity().to_json();
        ASSERT_TRUE(createdIdentity) << createdIdentity.error().what();
        EXPECT_EQ(*createdIdentity, *identity);
        auto entityId = temporary->entity_id();
        auto replicated =
            wait_for_server(universe, "the temporary Player slave",
                            [&](WorldServer& world, Player& selected) {
                                return selected.entity_id() == original->entity_id() &&
                                       has_server_replica(world, entityId, *id);
                            });
        ASSERT_TRUE(replicated) << replicated.error().what();

        auto removed = run_request(universe, Operation::Remove, *id);
        ASSERT_TRUE(removed) << removed.error().what();
        EXPECT_EQ(removed->get<bool>("temporary"), true);
        EXPECT_EQ(removed->get<bool>("loaded"), false);
        EXPECT_EQ(removed->get<bool>("inWorld"), false);
        EXPECT_EQ(context->eval<bool>("return state(first:result().uuid) == nil and "
                                      "state(second:result().uuid).temporary"),
                  true);
        EXPECT_FALSE(temporary->in_world());
        EXPECT_EQ(client->player_storage()->player_count(), savedCount);
        expect_no_saved_character(universe, *id);
        auto despawned =
            wait_for_server(universe, "temporary Player removal",
                            [&](WorldServer& world, Player&) { return !world.entity(entityId); });
        ASSERT_TRUE(despawned) << despawned.error().what();
    });

const GameTestRegistration CONTROL_TEMPORARY(
    "CharacterSession", "TemporaryControlWarpAndDisconnectNeverPersistTemporaryPlayer",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        auto written = write_test_assets(overlay, {{"player.config.patch", R"([
              {"op":"add","path":"/genericScriptContexts/sessionControl","value":"/sessionControl.lua"}
            ])"},
                                                   {"sessionControl.lua", R"LUA(
function update()
  if player.getProperty("sessionStep") then
    player.controlAction("up")
    player.setProperty("sessionStep", nil)
  end
end
)LUA"},
                                                   {"sessionInput.tech", R"({
              "name":"sessionInput", "type":"Head", "scripts":["/sessionTech.lua"],
              "description":"Session input", "shortDescription":"Session input",
              "rarity":"common", "icon":"/interface/missing.png"
            })"},
                                                   {"sessionTech.lua", R"LUA(
function update(args)
  player.setProperty("sessionTech", args.moves)
end
)LUA"},
                                                   {"sessionTool.activeitem", R"({
              "itemName":"sessiontool", "rarity":"common", "twoHanded":true,
              "inventoryIcon":"/assetmissing.png", "animation":{}, "scripts":["/sessionTool.lua"]
            })"},
                                                   {"sessionTool.lua", R"LUA(
function update(dt, mode, shift, moves)
  player.setProperty("sessionTool", {mode=mode, shift=shift, left=moves.left or false,
                                     right=moves.right or false, up=moves.up or false})
end
)LUA"}});
        ASSERT_TRUE(written) << written.error().what();
        auto root = create_private_overlay_root(fixture.root_settings(), *directory, overlay);
        ASSERT_TRUE(root) << root.error().what();
        CharacterSession session;
        auto started = session.start(**root);
        ASSERT_TRUE(started) << started.error().what();
        auto& universe = *session.universe;
        auto client = universe.client();
        auto original = client->main_player();
        auto originalUuid = client->client_context()->player_uuid();
        auto lua = LuaRoot::create(**root);
        ASSERT_TRUE(lua) << lua.error().what();
        auto script = (*lua)->create_context(StringList{});
        ASSERT_TRUE(script) << script.error().what();
        auto callbacks = lua_bindings::make_universe_client_callbacks(**root, *client);
        ASSERT_TRUE(callbacks) << callbacks.error().what();
        ASSERT_TRUE(script->set_callbacks("universe", *callbacks));
        auto login = [&] { return script->eval<String>("return universe.originalPlayerUuid()"); };
        ASSERT_EQ(login(), originalUuid.hex());
        auto storage = client->player_storage();
        auto savedCount = storage->player_count();
        auto order = storage->get_metadata("order");
        auto metadataPath = File::relative_to(universe.storage_directory(), "player/metadata");
        auto metadata = File::read_file_string(metadataPath);
        ASSERT_TRUE(metadata) << metadata.error().what();
        auto identity = original->identity().to_json();
        ASSERT_TRUE(identity) << identity.error().what();
        auto creating = client->request_create_character(*identity);
        auto settled = update_until(universe, "the temporary character to control",
                                    [&] { return creating.finished(); });
        ASSERT_TRUE(settled) << settled.error().what();
        auto created = completed(creating);
        ASSERT_TRUE(created) << created.error().what();
        auto id = created->get<String>("uuid").and_then(
            [](String const& hex) { return Uuid::from_hex(hex.utf8()); });
        ASSERT_TRUE(id) << id.error().what();
        auto temporary = secondary(*client, *id);
        ASSERT_TRUE(temporary);
        auto const shipOrigin = temporary->operation_origin();
        auto const originalOrigin = original->operation_origin();
        auto const connection = client->client_context()->connection_id();
        ASSERT_EQ(shipOrigin.connection(), connection);
        EXPECT_TRUE(shipOrigin.same_session(originalOrigin));
        EXPECT_NE(shipOrigin, originalOrigin);
        EXPECT_EQ(universe.world_client()->connection_origin(connection + 1), OperationOrigin{});
        auto controlled = run_request(universe, Operation::Control, *id);
        ASSERT_TRUE(controlled) << controlled.error().what();
        EXPECT_EQ(controlled->get<bool>("controlled"), true);
        EXPECT_EQ(controlled->get<bool>("temporary"), true);
        EXPECT_EQ(client->main_player(), temporary);
        EXPECT_EQ(client->client_context()->player_uuid(), originalUuid);
        EXPECT_EQ(universe.world_client()->origin_player(shipOrigin), temporary->entity_id());
        EXPECT_EQ(universe.world_client()->origin_player(originalOrigin), original->entity_id());
        EXPECT_EQ(login(), originalUuid.hex());
        EXPECT_EQ(script->eval<String>("return universe.clientUuid()"), originalUuid.hex());
        auto items = (*root)->content().get<ItemDatabase>();
        ASSERT_TRUE(items) << items.error().what();
        auto descriptor = ItemDescriptor::create("sessiontool", 1, JsonObject{});
        ASSERT_TRUE(descriptor) << descriptor.error().what();
        for (auto const& player : {temporary, original}) {
            ASSERT_TRUE(player->stop_lounging());
            ASSERT_TRUE(player->override_tech(StringList{"sessionInput"}));
            auto tool = (*items)->item(*descriptor);
            ASSERT_TRUE(tool && *tool);
            ASSERT_TRUE(player->inventory()->set_swap_slot_item(*tool));
            ASSERT_TRUE(player->refresh_items());
        }

        // Switch synchronously: no world tick can consume these inputs before the handoff.
        temporary->move_left();
        temporary->set_move_vector({-1, 0});
        temporary->set_shifting(true);
        temporary->begin_primary_fire();
        ASSERT_TRUE(temporary->special(1));
        ASSERT_EQ(client->switch_player(originalUuid), true);
        ASSERT_EQ(client->main_player(), original);
        ASSERT_EQ(secondary(*client, *id), temporary);

        auto expectInput = [](Player const& player, std::string_view direction, bool keysHeld) {
            SCOPED_TRACE(player.entity_id());
            auto tech = player.get_generic_property("sessionTech");
            auto tool = player.get_generic_property("sessionTool");
            for (auto const& sample : {std::cref(tech), std::cref(tool)}) {
                EXPECT_EQ(sample.get().get<bool>("left"), false);
                EXPECT_EQ(sample.get().get<bool>("right"), direction == "right");
                EXPECT_EQ(sample.get().get<bool>("up"), direction == "up");
            }
            EXPECT_EQ(tech.get<bool>("special1"), keysHeld);
            EXPECT_EQ(tech.get<bool>("primaryFire"), keysHeld);
            EXPECT_EQ(tool.get<String>("mode"), keysHeld ? String("primary") : String("none"));
            EXPECT_EQ(tool.get<bool>("shift"), keysHeld);
        };
        // The secondary's generic script runs after movement. Neither consumer should
        // see its new command before the next tick, or inherit the old focus's input.
        temporary->set_generic_property("sessionStep", true);
        ASSERT_TRUE(universe.update());
        expectInput(*temporary, "", false);
        expectInput(*original, "", false);

        auto const& focused = client->main_player();
        focused->move_right();
        focused->set_shifting(true);
        focused->begin_primary_fire();
        ASSERT_TRUE(focused->special(1));
        ASSERT_TRUE(universe.update());
        expectInput(*temporary, "up", false);
        expectInput(*original, "right", true);
        focused->end_primary_fire();
        focused->set_shifting(false);
        for (auto const& player : {temporary, original}) {
            ASSERT_TRUE(player->override_tech(std::nullopt));
            ASSERT_TRUE(player->inventory()->set_swap_slot_item({}));
            ASSERT_TRUE(player->refresh_items());
        }

        controlled = run_request(universe, Operation::Control, *id);
        ASSERT_TRUE(controlled) << controlled.error().what();
        auto skipped = storage->save_player(*temporary);
        ASSERT_TRUE(skipped) << skipped.error().what();
        EXPECT_TRUE(skipped->is_null());
        auto originalSave = storage->get_player_data(originalUuid);
        ASSERT_TRUE(originalSave) << originalSave.error().what();
        EXPECT_FALSE(temporary->disk_load(*originalSave));
        EXPECT_EQ(temporary->uuid(), *id);

        auto arrival = warp_to(universe, InstanceWorldId("outpost"));
        ASSERT_TRUE(arrival) << arrival.error().what();
        EXPECT_EQ(client->main_player(), temporary);
        auto const outpostOrigin = temporary->operation_origin();
        EXPECT_EQ(outpostOrigin.connection(), connection);
        EXPECT_FALSE(universe.world_client()->origin_active(shipOrigin));
        EXPECT_EQ(universe.world_client()->origin_player(outpostOrigin), temporary->entity_id());
        EXPECT_TRUE(temporary->is_temporary());
        EXPECT_EQ(login(), originalUuid.hex());
        EXPECT_EQ(script->eval<String>("return universe.serverUuid()"),
                  client->client_context()->server_uuid().hex());
        expect_no_saved_character(universe, *id);
        original->set_generic_property("characterSessionMarker", "persistent while secondary");
        auto closedWorld = universe.world_client();
        auto cancelled = client->request_create_character(*identity);
        auto disconnected = client->disconnect();
        ASSERT_TRUE(disconnected) << disconnected.error().what();
        EXPECT_EQ(cancelled.status(), RpcPromiseStatus::Cancelled);
        EXPECT_EQ(script->eval<bool>(R"lua(
            for _, query in ipairs({"time", "serverUuid", "originalPlayerUuid", "clientUuid",
                                    "connectionId", "playerCount", "serverOpenProtocolVersion"}) do
                local ok, err = pcall(universe[query])
                assert(not ok and string.find(err, "not connected", 1, true), query)
            end
            return true
        )lua"),
                  true);
        EXPECT_FALSE(client->main_player());
        EXPECT_TRUE(client->secondary_players().empty());
        EXPECT_FALSE(temporary->in_world());
        EXPECT_FALSE(client->set_main_player(temporary));
        std::weak_ptr<Player> retired = temporary;
        temporary.reset();
        EXPECT_TRUE(retired.expired());
        EXPECT_FALSE(closedWorld->in_world());
        EXPECT_FALSE(closedWorld->origin_active(outpostOrigin));
        EXPECT_EQ(closedWorld->connection_origin(connection), OperationOrigin{});
        EXPECT_EQ(storage->player_count(), savedCount);
        EXPECT_EQ(storage->get_metadata("order"), order);
        auto storedMetadata = File::read_file_string(metadataPath);
        ASSERT_TRUE(storedMetadata) << storedMetadata.error().what();
        EXPECT_EQ(*storedMetadata, *metadata);
        EXPECT_EQ(saved_marker(universe, originalUuid), String("persistent while secondary"));
        expect_no_saved_character(universe, *id);
    });

const GameTestRegistration CHARACTER_APPEARANCE(
    "CharacterSession", "BusyAndTeamOverridesFollowCharacterUntilDisconnect",
    [](GameTest& fixture) {
        CharacterSession session;
        auto started = session.start(fixture.root());
        ASSERT_TRUE(started) << started.error().what();
        auto& universe = *session.universe;
        auto client = universe.client();
        auto original = client->main_player();
        auto login = client->client_context()->player_uuid();
        auto alternate = save_character(*client, "Alternate");
        ASSERT_TRUE(alternate);
        ASSERT_TRUE(original->set_team_name(String("Party alias")));
        ASSERT_TRUE(original->set_team_portrait(JsonArray{}));
        ASSERT_TRUE(original->set_busy_indicator_hidden(PlayerBusyState::Menu, true));
        ASSERT_TRUE(original->set_busy_states(true, true));
        EXPECT_EQ(original->effects_animator()->state("busy"), String("chatting"));
        auto expectDefault = [](Player& player) {
            EXPECT_FALSE(player.team_name());
            EXPECT_TRUE(player.team_portrait().is_null());
            EXPECT_EQ(player.busy_state(), PlayerBusyState::None);
            EXPECT_FALSE(player.busy_indicator_hidden(PlayerBusyState::Menu));
            EXPECT_EQ(player.effects_animator()->state("busy"), String("none"));
        };
        ASSERT_TRUE(run_request(universe, Operation::Add, *alternate));
        ASSERT_TRUE(run_request(universe, Operation::Control, *alternate));
        expectDefault(*client->main_player());
        EXPECT_EQ(original->busy_state(), PlayerBusyState::None);
        EXPECT_EQ(original->effects_animator()->state("busy"), String("none"));
        ASSERT_TRUE(run_request(universe, Operation::Control, login));
        ASSERT_EQ(client->main_player(), original);
        EXPECT_EQ(original->team_name(), String("Party alias"));
        EXPECT_EQ(original->team_portrait(), Json(JsonArray{}));
        EXPECT_TRUE(original->busy_indicator_hidden(PlayerBusyState::Menu));
        auto saved = client->player_storage()->load_player(login);
        ASSERT_TRUE(saved);
        expectDefault(**saved);

        ASSERT_TRUE(original->set_busy_states(false, true));
        ASSERT_TRUE(client->disconnect());
        auto server = universe.server();
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (server->number_of_clients() && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        ASSERT_EQ(server->number_of_clients(), 0u);
        ASSERT_TRUE(client->set_main_player(original));
        auto pair = LocalPacketSocket::open_pair();
        ASSERT_TRUE(server->add_client(UniverseConnection(std::move(pair.first))));
        auto connected =
            client->connect(UniverseConnection(std::move(pair.second)), true, "", "", false);
        ASSERT_TRUE(connected) << connected.error().what();
        ASSERT_FALSE(*connected) << (*connected)->utf8();
        ASSERT_EQ(client->main_player(), original);
        expectDefault(*original);
        ASSERT_TRUE(original->set_team_name(String("Local only")));
        ASSERT_TRUE(original->set_busy_indicator_hidden(PlayerBusyState::Menu, true));
        auto arrived = update_until(
            universe, "login after reconnect",
            [&] { return original->in_world() && !original->is_teleporting(); },
            TestUniverse::WORLD_ENTRY_TIMEOUT);
        ASSERT_TRUE(arrived) << arrived.error().what();
        auto switched = client->switch_player(*alternate);
        ASSERT_TRUE(switched) << switched.error().what();
        ASSERT_TRUE(*switched);
        ASSERT_EQ(client->main_player(), original);
        EXPECT_EQ(original->uuid(), *alternate);
        expectDefault(*original);
    });

const GameTestRegistration ADD_CONTROL_REMOVE(
    "CharacterSession", "AddControlRemoveReplicatesAndPersistsIndependently",
    [](GameTest& fixture) {
        CharacterSession session;
        auto started = session.start(fixture.root());
        ASSERT_TRUE(started) << started.error().what();
        auto& universe = *session.universe;
        auto client = universe.client();
        auto context = client->client_context();
        auto originalUuid = context->player_uuid();
        auto original = client->main_player();
        auto originalEntity = original->entity_id();
        auto alternateUuid = save_character(*client, "Character session alternate");
        ASSERT_TRUE(alternateUuid) << alternateUuid.error().what();

        auto add = client->request_character(Operation::Add, *alternateUuid);
        EXPECT_EQ(add.status(), RpcPromiseStatus::Pending);
        EXPECT_FALSE(secondary(*client, *alternateUuid));
        auto settled = update_until(universe, "the add request", [&] { return add.finished(); });
        ASSERT_TRUE(settled) << settled.error().what();
        auto added = completed(add);
        ASSERT_TRUE(added) << added.error().what();
        auto alternate = secondary(*client, *alternateUuid);
        ASSERT_TRUE(alternate);
        auto alternateEntity = alternate->entity_id();
        EXPECT_EQ(added->get<std::int64_t>("entityId"), alternateEntity);
        EXPECT_NE(alternateEntity, originalEntity);
        EXPECT_TRUE(alternate->is_master());
        EXPECT_EQ(universe.world_client()->entity(alternateEntity), alternate);
        OperationOrigin serverOriginal;
        auto replicated =
            wait_for_server(universe, "the alternate slave beside the original",
                            [&](WorldServer& world, Player& focused) {
                                serverOriginal = focused.operation_origin();
                                return focused.entity_id() == originalEntity &&
                                       has_server_replica(world, alternateEntity, *alternateUuid);
                            });
        ASSERT_TRUE(replicated) << replicated.error().what();

        alternate->set_generic_property("characterSessionMarker", "alternate edit");
        auto controlled = run_request(universe, Operation::Control, *alternateUuid);
        ASSERT_TRUE(controlled) << controlled.error().what();
        EXPECT_EQ(controlled->get<bool>("controlled"), true);
        EXPECT_EQ(client->main_player(), alternate);
        EXPECT_EQ(secondary(*client, originalUuid), original);
        EXPECT_EQ(universe.world_client()->client_state().player_id(), alternateEntity);
        EXPECT_EQ(client->client_context(), context);
        EXPECT_EQ(context->player_uuid(), originalUuid);
        EXPECT_EQ(universe.server()->uuid_for_client(context->connection_id()), originalUuid);
        EXPECT_TRUE(client->player_on_own_ship());
        auto focused =
            wait_for_server(universe, "the server selecting the alternate entity",
                            [&](WorldServer& world, Player& selected) {
                                if (selected.entity_id() != alternateEntity ||
                                    !has_server_replica(world, originalEntity, originalUuid))
                                    return false;
                                EXPECT_EQ(world.origin_player(serverOriginal), originalEntity);
                                EXPECT_EQ(world.origin_player(selected.operation_origin()),
                                          alternateEntity);
                                return true;
                            });
        ASSERT_TRUE(focused) << focused.error().what();

        auto reject = client->request_character(Operation::Remove, *alternateUuid);
        settled = update_until(universe, "the rejected removal", [&] { return reject.finished(); });
        ASSERT_TRUE(settled) << settled.error().what();
        EXPECT_EQ(reject.status(), RpcPromiseStatus::Failed);
        EXPECT_EQ(client->main_player(), alternate);
        EXPECT_EQ(universe.world_client()->entity(alternateEntity), alternate);

        // This edit was made after Control persisted both characters. Removal must
        // publish the newer state to the original save, not the focused save.
        original->set_generic_property("characterSessionMarker", "original edit after control");
        auto removed = run_request(universe, Operation::Remove, originalUuid);
        ASSERT_TRUE(removed) << removed.error().what();
        EXPECT_FALSE(original->in_world());
        EXPECT_FALSE(universe.world_client()->entity(originalEntity));
        auto despawned =
            wait_for_server(universe, "the server removing only the original entity",
                            [&](WorldServer& world, Player& selected) {
                                if (selected.entity_id() != alternateEntity ||
                                    world.entity(originalEntity))
                                    return false;
                                EXPECT_TRUE(world.origin_active(serverOriginal));
                                EXPECT_EQ(world.origin_player(serverOriginal), NULL_ENTITY_ID);
                                return true;
                            });
        ASSERT_TRUE(despawned) << despawned.error().what();

        EXPECT_EQ(saved_marker(universe, originalUuid), String("original edit after control"));
        EXPECT_EQ(saved_marker(universe, *alternateUuid), String("alternate edit"));
        auto lua = LuaRoot::create(fixture.root());
        ASSERT_TRUE(lua) << lua.error().what();
        auto script = (*lua)->create_context(StringList{});
        ASSERT_TRUE(script) << script.error().what();
        auto callbacks = universe.world_client()->lua_thread_callbacks();
        ASSERT_TRUE(callbacks && callbacks->get("universe"));
        ASSERT_TRUE(script->set_callbacks("universe", callbacks->get("universe")->get()));
        EXPECT_EQ(script->eval<String>("return universe.originalPlayerUuid()"), originalUuid.hex());
    });

const GameTestRegistration ORDERED_CHARACTER_ROSTER(
    "CharacterSession", "RosterKeepsStorageOrderAndAppendsTemporariesMainFirst",
    [](GameTest& fixture) {
        CharacterSession session;
        auto started = session.start(fixture.root());
        ASSERT_TRUE(started) << started.error().what();
        auto& universe = *session.universe;
        auto client = universe.client();
        auto original = client->main_player();
        auto const originalId = client->client_context()->player_uuid();
        auto liveId = save_character(*client, "saved before joining");
        ASSERT_TRUE(liveId) << liveId.error().what();
        auto offlineId = save_character(*client, "offline save");
        ASSERT_TRUE(offlineId) << offlineId.error().what();
        auto added = run_request(universe, Operation::Add, *liveId);
        ASSERT_TRUE(added) << added.error().what();
        auto live = secondary(*client, *liveId);
        ASSERT_TRUE(live);

        auto identity = original->identity().to_json();
        ASSERT_TRUE(identity) << identity.error().what();
        auto createTemporary = [&]() -> std::expected<Uuid, StarException> {
            auto requested = client->request_create_character(*identity, {}, StringMap<String>{});
            auto settled = update_until(universe, "a temporary roster member",
                                        [&] { return requested.finished(); });
            if (!settled)
                return std::unexpected(std::move(settled.error()));
            return completed(requested)
                .and_then([](Json const& state) { return state.get<String>("uuid"); })
                .and_then([](String const& hex) { return Uuid::from_hex(hex.utf8()); });
        };
        auto firstTemporaryId = createTemporary();
        ASSERT_TRUE(firstTemporaryId) << firstTemporaryId.error().what();
        auto secondTemporaryId = createTemporary();
        ASSERT_TRUE(secondTemporaryId) << secondTemporaryId.error().what();
        auto controlled = run_request(universe, Operation::Control, *secondTemporaryId);
        ASSERT_TRUE(controlled) << controlled.error().what();
        auto firstTemporary = secondary(*client, *firstTemporaryId);
        auto secondTemporary = client->main_player();
        ASSERT_TRUE(firstTemporary);
        ASSERT_EQ(secondTemporary->uuid(), *secondTemporaryId);
        ASSERT_TRUE(original->set_name("live original"));
        ASSERT_TRUE(live->set_name("live secondary"));
        ASSERT_TRUE(firstTemporary->set_name("first temporary"));
        ASSERT_TRUE(secondTemporary->set_name("second temporary"));
        auto storage = client->player_storage();
        ASSERT_TRUE(storage->move_to_front(*liveId));
        ASSERT_TRUE(storage->move_to_front(*offlineId));

        auto roster = client->characters();
        ASSERT_TRUE(roster) << roster.error().what();
        ASSERT_EQ(roster->size(), 5u);
        auto expectRow = [&](std::size_t index, Uuid const& id, String const& name,
                             std::optional<EntityId> entityId, bool temporary, bool focused) {
            auto const& row = (*roster)[index];
            EXPECT_EQ(row.get<String>("uuid"), id.hex());
            EXPECT_EQ(row.get<String>("name"), name);
            EXPECT_EQ(row.get<String>("species"), original->species());
            EXPECT_EQ(row.get<bool>("loaded"), entityId.has_value());
            EXPECT_EQ(row.get<bool>("inWorld"), entityId.has_value());
            EXPECT_EQ(row.get<bool>("temporary"), temporary);
            EXPECT_EQ(row.get<bool>("controlled"), focused);
            if (entityId)
                EXPECT_EQ(row.get<std::int64_t>("entityId"), *entityId);
            else
                EXPECT_FALSE(row.get("entityId"));
        };
        expectRow(0, *offlineId, "offline save", {}, false, false);
        expectRow(1, *liveId, "live secondary", live->entity_id(), false, false);
        expectRow(2, originalId, "live original", original->entity_id(), false, false);
        expectRow(3, *secondTemporaryId, "second temporary", secondTemporary->entity_id(), true,
                  true);
        expectRow(4, *firstTemporaryId, "first temporary", firstTemporary->entity_id(), true,
                  false);

        // A partial disk load can leave a malformed UUID on a live instance.
        // The roster must report the lookup error, not fall back to a saved row.
        auto restoreId = make_scope_exit([&] {
            EXPECT_FALSE(live->disk_load(JsonObject{{"uuid", liveId->hex()}}));
            EXPECT_EQ(live->uuid(), *liveId);
        });
        ASSERT_FALSE(live->disk_load(JsonObject{{"uuid", "not-a-uuid"}}));
        auto invalidId = live->uuid();
        ASSERT_FALSE(invalidId);
        auto invalidRoster = client->characters();
        ASSERT_FALSE(invalidRoster);
        EXPECT_EQ(invalidRoster.error().what(), invalidId.error().what());
    });

const GameTestRegistration REPLACE_CURRENT(
    "CharacterSession", "ReplaceRetainsTheOtherLiveCharacter", [](GameTest& fixture) {
        CharacterSession session;
        auto started = session.start(fixture.root());
        ASSERT_TRUE(started) << started.error().what();
        auto& universe = *session.universe;
        auto client = universe.client();
        auto original = client->main_player();
        auto originalEntity = original->entity_id();
        auto retainedUuid = save_character(*client, "Character session retained");
        ASSERT_TRUE(retainedUuid) << retainedUuid.error().what();
        auto replacementUuid = save_character(*client, "Character session replacement");
        ASSERT_TRUE(replacementUuid) << replacementUuid.error().what();
        auto added = run_request(universe, Operation::Add, *retainedUuid);
        ASSERT_TRUE(added) << added.error().what();
        auto retained = secondary(*client, *retainedUuid);
        ASSERT_TRUE(retained);
        auto retainedEntity = retained->entity_id();
        auto retainedEpoch = retained->presentation_epoch();

        auto replaced = run_request(universe, Operation::Replace, *replacementUuid);
        ASSERT_TRUE(replaced) << replaced.error().what();
        auto replacement = client->main_player();
        ASSERT_TRUE(replacement);
        EXPECT_EQ(replacement->uuid(), *replacementUuid);
        EXPECT_FALSE(original->in_world());
        EXPECT_EQ(secondary(*client, *retainedUuid), retained);
        EXPECT_EQ(retained->presentation_epoch(), retainedEpoch);
        EXPECT_EQ(universe.world_client()->entity(retainedEntity), retained);
        EXPECT_EQ(universe.world_client()->client_state().player_id(), replacement->entity_id());
        auto replacementEntity = replacement->entity_id();
        auto replicated =
            wait_for_server(universe, "the replacement and retained server entities",
                            [&](WorldServer& world, Player& focused) {
                                return focused.entity_id() == replacementEntity &&
                                       focused.uuid() == *replacementUuid &&
                                       has_server_replica(world, retainedEntity, *retainedUuid) &&
                                       !world.entity(originalEntity);
                            });
        EXPECT_TRUE(replicated) << replicated.error().what();
    });

const GameTestRegistration REPLACE_SAVE_FAILURE(
    "CharacterSession", "ReplaceSaveFailureKeepsFocusAndAllowsRetry", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto overlay = File::relative_to(*directory, "assets");
        ASSERT_TRUE(File::create_directory(overlay));
        ASSERT_TRUE(File::write_file(
            String(
                R"([{"op":"add","path":"/genericScriptContexts/teardownProbe","value":"/teardownProbe.lua"}])"),
            File::relative_to(overlay, "player.config.patch")));
        ASSERT_TRUE(File::write_file(String(R"LUA(
function uninit()
  if not player.getProperty("characterSessionTeardownProbe") then return end
  local previous = player.getProperty("characterSessionMarker")
  player.setProperty("characterSessionMarker",
    previous == "first teardown" and "second teardown" or "first teardown")
  sb.logInfo("character session teardown save probe")
end
)LUA"),
                                     File::relative_to(overlay, "teardownProbe.lua")));
        auto settings = private_root_settings(fixture.root_settings(), *directory, overlay,
                                              "character-session.config");
        auto root = Root::create(settings);
        ASSERT_TRUE(root) << root.error().what();
        CharacterSession session;
        auto started = session.start(**root);
        ASSERT_TRUE(started) << started.error().what();
        auto& universe = *session.universe;
        auto client = universe.client();
        auto original = client->main_player();
        auto originalUuid = client->client_context()->player_uuid();
        auto originalEntity = original->entity_id();
        auto candidate = save_character(*client, "Character session retry candidate");
        ASSERT_TRUE(candidate) << candidate.error().what();
        auto const stage =
            File::relative_to(File::relative_to(universe.storage_directory(), "player"),
                              originalUuid.hex() + ".player.new");

        {
            auto const originalEpoch = original->presentation_epoch();
            bool collisionCreated = false;
            auto cleanup = make_scope_exit([&] {
                client->player_reload_pre_callback() = {};
                if (collisionCreated)
                    EXPECT_TRUE(File::remove(stage));
            });
            // Inject after the periodic autosave and the initial preflight writes.
            // A real UI can mutate the outgoing player here by settling its cursor item.
            client->player_reload_pre_callback() = [&](bool) -> std::expected<void, StarException> {
                auto occupied = File::write_file(String("owned staging collision"), stage);
                if (!occupied)
                    return std::unexpected(std::move(occupied.error()));
                collisionCreated = true;
                original->set_generic_property("characterSessionMarker", "edit at cutover");
                return {};
            };
            auto request = client->request_character(Operation::Replace, *candidate);
            auto settled = update_until(universe, "the failed replacement",
                                        [&] { return request.finished(); });
            ASSERT_TRUE(settled) << settled.error().what();
            ASSERT_TRUE(collisionCreated) << "The replacement must reach the post-UI save";
            EXPECT_EQ(request.status(), RpcPromiseStatus::Failed);
            EXPECT_EQ(File::read_file_string(stage), String("owned staging collision"));
            EXPECT_EQ(saved_marker(universe, originalUuid), String(""));
            EXPECT_EQ(client->main_player(), original);
            EXPECT_EQ(universe.world_client()->client_state().player_id(), originalEntity);
            EXPECT_EQ(universe.world_client()->entity(originalEntity), original);
            EXPECT_EQ(original->presentation_epoch(), originalEpoch);
            EXPECT_FALSE(secondary(*client, *candidate));
        }

        {
            // The real uninit hook changes the snapshot and occupies the staging file only
            // after the post-UI save. Reject the final write, not the earlier preflight.
            class TeardownCollision final : public LogSink {
            public:
                explicit TeardownCollision(String path) : path_(std::move(path)) {
                    set_level(LogLevel::Info);
                }
                std::expected<void, StarException> log(std::string_view message,
                                                       LogLevel) override {
                    if (std::this_thread::get_id() != clientThread_ || created ||
                        !message.contains("character session teardown save probe"))
                        return {};
                    auto written = File::write_file(String("owned teardown collision"), path_);
                    created = bool(written);
                    return written;
                }
                bool created = false;
            private:
                String path_;
                std::thread::id clientThread_ = std::this_thread::get_id();
            };
            auto sink = std::make_shared<TeardownCollision>(stage);
            (*root)->logger().add_sink(sink);
            auto cleanup = make_scope_exit([&] {
                (*root)->logger().remove_sink(sink);
                if (sink->created)
                    EXPECT_TRUE(File::remove(stage));
            });
            original->set_generic_property("characterSessionTeardownProbe", true);
            auto const originalEpoch = original->presentation_epoch();
            auto failed = run_request(universe, Operation::Replace, *candidate);
            EXPECT_FALSE(failed);
            ASSERT_TRUE(sink->created);
            EXPECT_EQ(File::read_file_string(stage), String("owned teardown collision"));
            EXPECT_EQ(saved_marker(universe, originalUuid), String("edit at cutover"));
            EXPECT_EQ(original->get_generic_property("characterSessionMarker"), "first teardown");
            EXPECT_GT(original->presentation_epoch(), originalEpoch);
            EXPECT_EQ(client->main_player(), original);
            EXPECT_EQ(universe.world_client()->client_state().player_id(), originalEntity);
            EXPECT_EQ(universe.world_client()->entity(originalEntity), original);
            EXPECT_FALSE(secondary(*client, *candidate));
        }

        auto retried = run_request(universe, Operation::Replace, *candidate);
        ASSERT_TRUE(retried) << retried.error().what();
        EXPECT_EQ(client->main_player()->uuid(), *candidate);
        EXPECT_FALSE(original->in_world());
        EXPECT_EQ(saved_marker(universe, originalUuid), String("second teardown"));
    });

const GameTestRegistration RECONNECT_SAVE_FAILURE(
    "CharacterSession", "RetainedSaveWinsOverStaleCharacterSelection", [](GameTest& fixture) {
        CharacterSession session;
        auto started = session.start(fixture.root());
        ASSERT_TRUE(started) << started.error().what();
        auto& universe = *session.universe;
        auto client = universe.client();
        auto original = client->main_player();
        auto uuid = original->uuid();
        ASSERT_TRUE(uuid) << uuid.error().what();
        auto stale = client->player_storage()->load_player(*uuid);
        ASSERT_TRUE(stale) << stale.error().what();
        ASSERT_NE(*stale, original);
        original->set_generic_property("characterSessionMarker", "unsaved before disconnect");
        auto stage = File::relative_to(File::relative_to(universe.storage_directory(), "player"),
                                       uuid->hex() + ".player.new");
        ASSERT_TRUE(File::write_file(String("owned staging collision"), stage));
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove(stage)); });
        auto disconnected = client->disconnect();
        EXPECT_FALSE(disconnected);
        EXPECT_FALSE(client->main_player());
        ASSERT_TRUE(File::remove(stage));
        cleanup.release();
        auto selected = client->set_main_player(*stale);
        ASSERT_TRUE(selected) << selected.error().what();
        EXPECT_EQ(client->main_player(), original);
        EXPECT_EQ(saved_marker(universe, *uuid), String("unsaved before disconnect"));
    });

const GameTestRegistration DEATH_WARP(
    "CharacterSession", "DeadSecondaryCannotTakeControlAndRevivesOnOwnShip", [](GameTest& fixture) {
        CharacterSession session;
        auto started = session.start(fixture.root());
        ASSERT_TRUE(started) << started.error().what();
        auto& universe = *session.universe;
        auto client = universe.client();
        auto original = client->main_player();
        auto ship = universe.current_player_world();
        auto alternateUuid = save_character(*client, "Character session revived");
        ASSERT_TRUE(alternateUuid) << alternateUuid.error().what();
        auto added = run_request(universe, Operation::Add, *alternateUuid);
        ASSERT_TRUE(added) << added.error().what();
        auto alternate = secondary(*client, *alternateUuid);
        ASSERT_TRUE(alternate);
        auto shipEpoch = alternate->presentation_epoch();

        auto departure = warp_to(universe, InstanceWorldId("outpost"));
        ASSERT_TRUE(departure) << departure.error().what();
        auto world = universe.world_client();
        ASSERT_EQ(secondary(*client, *alternateUuid), alternate);
        ASSERT_TRUE(alternate->in_world());
        EXPECT_GT(alternate->presentation_epoch(), shipEpoch);
        EXPECT_EQ(world->entity(alternate->entity_id()), alternate);
        // Pin this destination's death rule rather than relying on patched assets.
        world->set_respawn_in_world(false);
        auto killed = alternate->kill();
        ASSERT_TRUE(killed) << killed.error().what();
        auto control = client->request_character(Operation::Control, *alternateUuid);
        auto settled = update_until(universe, "the rejected dead-character control",
                                    [&] { return control.finished(); });
        ASSERT_TRUE(settled) << settled.error().what();
        EXPECT_EQ(control.status(), RpcPromiseStatus::Failed);
        EXPECT_EQ(client->main_player(), original);
        EXPECT_EQ(world->client_state().player_id(), original->entity_id());
        ASSERT_TRUE(alternate->is_dead());
        ASSERT_FALSE(alternate->in_world());
        auto deadEpoch = alternate->presentation_epoch();

        auto returned = warp_to(universe, ship);
        ASSERT_TRUE(returned) << returned.error().what();
        auto revived = update_until(universe, "the secondary reviving on the ship",
                                    [&] { return alternate->in_world() && !alternate->is_dead(); });
        ASSERT_TRUE(revived) << revived.error().what();
        EXPECT_EQ(secondary(*client, *alternateUuid), alternate);
        EXPECT_GT(alternate->presentation_epoch(), deadEpoch);
        EXPECT_TRUE(alternate->is_master());
        EXPECT_EQ(universe.world_client()->entity(alternate->entity_id()), alternate);
        auto retried = run_request(universe, Operation::Control, *alternateUuid);
        ASSERT_TRUE(retried) << retried.error().what();
        EXPECT_EQ(client->main_player(), alternate);
    });

const GameTestRegistration LUA_REQUESTS(
    "CharacterSession", "LuaPromisesRejectInvalidOrExpiredRequestsAndAllowRetry",
    [](GameTest& fixture) {
        CharacterSession session;
        auto started = session.start(fixture.root());
        ASSERT_TRUE(started) << started.error().what();
        auto& universe = *session.universe;
        auto client = universe.client();
        auto original = client->main_player();
        auto originalUuid = client->client_context()->player_uuid();
        auto candidate = save_character(*client, "Character session Lua candidate");
        ASSERT_TRUE(candidate) << candidate.error().what();

        auto lua = LuaRoot::create(fixture.root());
        ASSERT_TRUE(lua) << lua.error().what();
        auto context = (*lua)->create_context(StringList{});
        ASSERT_TRUE(context) << context.error().what();
        auto callbacks = lua_bindings::make_client_character_callbacks(*client);
        ASSERT_TRUE(callbacks) << callbacks.error().what();
        ASSERT_TRUE(context->set_callbacks("client", *callbacks));
        ASSERT_TRUE(context->set_path("candidate", candidate->hex()));
        // pcall observes the binding diagnostic without emitting a script error log.
        auto queued = context->eval<bool>(R"lua(
    local ok = pcall(client.replaceCharacter, string.rep("g", 32))
    assert(not ok, "non-hex UUID must fail at the Lua boundary")
    function candidateState()
      for _, character in ipairs(client.characters()) do
        if character.uuid == candidate then return character end
      end
    end
    assert(candidateState().name == "Character session Lua candidate" and not candidateState().loaded)
    adding = client.addCharacter(candidate)
    return adding:status() == "pending" and not candidateState().loaded
  )lua");
        ASSERT_EQ(queued, true) << (queued ? "The add must be queued until update"
                                           : queued.error().what());
        EXPECT_EQ(client->main_player(), original);
        auto settled = update_until(universe, "the Lua add promise", [&] {
            return context->eval<bool>("return adding:finished()");
        });
        ASSERT_TRUE(settled) << settled.error().what();
        auto alternate = secondary(*client, *candidate);
        ASSERT_TRUE(alternate);
        EXPECT_EQ(context->eval<bool>(R"lua(
    return adding:succeeded() and adding:result().inWorld and
        adding:result().entityId == candidateState().entityId and not candidateState().controlled
  )lua"),
                  true);

        std::stop_source scope;
        auto scoped = client->request_character(Operation::Control, *candidate, scope.get_token());
        EXPECT_EQ(scoped.status(), RpcPromiseStatus::Pending);
        scope.request_stop();
        auto missing = client->request_character(Operation::Replace, Uuid::nil());
        settled = update_until(universe, "the rejected missing-character request",
                               [&] { return missing.finished(); });
        ASSERT_TRUE(settled) << settled.error().what();
        EXPECT_EQ(scoped.status(), RpcPromiseStatus::Cancelled);
        EXPECT_EQ(missing.status(), RpcPromiseStatus::Failed);
        EXPECT_EQ(client->main_player(), original);
        EXPECT_EQ(universe.world_client()->client_state().player_id(), original->entity_id());

        auto controlling = context->eval<bool>(R"lua(
    controlling = client.controlCharacter(candidate)
    return controlling:status() == "pending"
  )lua");
        ASSERT_EQ(controlling, true)
            << (controlling ? "Control must be queued" : controlling.error().what());
        settled = update_until(universe, "the Lua control promise", [&] {
            return context->eval<bool>("return controlling:finished()");
        });
        ASSERT_TRUE(settled) << settled.error().what();
        EXPECT_EQ(context->eval<bool>(
                      "return controlling:succeeded() and candidateState().controlled"),
                  true);
        EXPECT_EQ(client->main_player(), alternate);

        auto pending = client->request_character(Operation::Control, originalUuid);
        EXPECT_EQ(pending.status(), RpcPromiseStatus::Pending);
        auto disconnected = client->disconnect();
        ASSERT_TRUE(disconnected) << disconnected.error().what();
        EXPECT_EQ(pending.status(), RpcPromiseStatus::Cancelled);
        EXPECT_FALSE(client->main_player());
        EXPECT_FALSE(original->in_world());
        EXPECT_FALSE(alternate->in_world());
    });

const GameTestRegistration OWNED_REFUNDS(
    "CharacterSession", "RejectedTileEditsRefundSecondaryWhoPaid", [](GameTest& fixture) {
        CharacterSession session;
        auto started = session.start(fixture.root());
        ASSERT_TRUE(started) << started.error().what();
        auto& universe = *session.universe;
        auto client = universe.client();
        auto world = universe.world_client();
        auto main = client->main_player();
        auto alternateId = save_character(*client, "Character session placement owner");
        ASSERT_TRUE(alternateId) << alternateId.error().what();
        auto added = run_request(universe, Operation::Add, *alternateId);
        ASSERT_TRUE(added) << added.error().what();
        auto alternate = secondary(*client, *alternateId);
        ASSERT_TRUE(alternate);

        auto materials = fixture.root().content().get<MaterialDatabase>();
        auto liquids = fixture.root().content().get<LiquidsDatabase>();
        auto items = fixture.root().content().get<ItemDatabase>();
        ASSERT_TRUE(materials) << materials.error().what();
        ASSERT_TRUE(liquids) << liquids.error().what();
        ASSERT_TRUE(items) << items.error().what();
        auto dirt = (*materials)->material_id("dirt");
        auto water = (*liquids)->liquid_id("water");
        ASSERT_TRUE(dirt) << dirt.error().what();
        ASSERT_TRUE(water) << water.error().what();
        auto material = (*materials)->material_item_drop(*dirt);
        auto liquid = (*liquids)->liquid_settings(*water);
        ASSERT_TRUE(material) << material.error().what();
        ASSERT_TRUE(*material);
        ASSERT_TRUE(liquid);
        ASSERT_TRUE(liquid->get().itemDrop);

        std::array<TileModification, 2> edits{PlaceMaterial{.layer = TileLayer::Foreground,
                                                            .material = *dirt,
                                                            .materialHueShift = {}},
                                              PlaceLiquid{.liquid = *water, .liquidLevel = 0.5f}};
        std::array<std::optional<Vec2I>, 2> positions;
        auto ready =
            update_until(universe, "loaded candidate tiles for material and liquid placement",
                         [&]() -> std::expected<bool, StarException> {
                             auto center = Vec2I::floor(main->position());
                             for (auto y = -6; y <= 6; ++y) {
                                 for (auto x = -6; x <= 6; ++x) {
                                     auto pos = center + Vec2I(x, y);
                                     for (std::size_t i = 0; i != edits.size(); ++i) {
                                         if (positions[i] || positions[1 - i] == pos)
                                             continue;
                                         auto valid = world->can_modify_tile(pos, edits[i], true);
                                         if (!valid)
                                             return std::unexpected(std::move(valid.error()));
                                         if (*valid)
                                             positions[i] = pos;
                                     }
                                     if (positions[0] && positions[1])
                                         return true;
                                 }
                             }
                             return false;
                         });
        ASSERT_TRUE(ready) << ready.error().what();

        std::array descriptors{material->singular(), liquid->get().itemDrop.singular()};
        std::array<std::uint64_t, 2> mainCounts;
        std::array<std::uint64_t, 2> alternateCounts;
        for (std::size_t i = 0; i != edits.size(); ++i) {
            auto marked =
                descriptors[i].apply_parameters({{"characterSessionRefund", "exact descriptor"}});
            ASSERT_TRUE(marked) << marked.error().what();
            descriptors[i] = std::move(*marked);
            mainCounts[i] = main->has_count_of_item(descriptors[i], true);
            ASSERT_TRUE(alternate->give_item(descriptors[i]));
            alternateCounts[i] = alternate->has_count_of_item(descriptors[i], true);
            ASSERT_GE(alternateCounts[i], 1u);

            auto item = (*items)->item(descriptors[i]);
            ASSERT_TRUE(item) << item.error().what();
            auto submitted = world->apply_tile_modifications({{*positions[i], edits[i]}}, true,
                                                             alternate->entity_id(), **item);
            ASSERT_TRUE(submitted) << submitted.error().what();
            ASSERT_TRUE(submitted->empty());
            auto paid = alternate->take_item(descriptors[i], false, true);
            ASSERT_TRUE(paid) << paid.error().what();
            ASSERT_EQ(paid->count(), 1u);
            ASSERT_EQ(alternate->has_count_of_item(descriptors[i], true), alternateCounts[i] - 1);
        }

        // Change only the authoritative state after prediction. The material becomes
        // protected; the liquid's unprotected destination becomes a solid block.
        constexpr DungeonId PROTECTED_AREA = 59;
        auto changed =
            universe.server()
                ->execute_for_client(client->client_context()->connection_id(),
                                     [&](WorldServer& server, std::shared_ptr<Player>)
                                         -> std::expected<void, StarException> {
                                         server.set_tile_protection_enabled(true);
                                         if (auto enabled =
                                                 server.set_tile_protection(PROTECTED_AREA, true);
                                             !enabled)
                                             return enabled;
                                         if (auto set =
                                                 server
                                                     .set_dungeon_id(RectI::with_size(*positions[0],
                                                                                      {1, 1}),
                                                                     PROTECTED_AREA);
                                             !set)
                                             return set;
                                         if (!server.is_tile_protected(*positions[0]))
                                             return std::unexpected(StarException(
                                                 "Material refund fixture tile is not protected"));
                                         auto blocked = server.modify_server_tile(*positions[1]);
                                         if (!blocked)
                                             return std::unexpected(std::move(blocked.error()));
                                         if (!*blocked || server.is_tile_protected(*positions[1]))
                                             return std::unexpected(
                                                 StarException("Liquid refund fixture needs a "
                                                               "loaded, unprotected tile"));
                                         (*blocked)->get().foreground = *dirt;
                                         (*blocked)->get().update_collision(CollisionKind::Block);
                                         return {};
                                     });
        ASSERT_EQ(changed, true);

        auto refunded =
            update_until(universe, "server rejection refunding both exact descriptors", [&] {
                return alternate->has_count_of_item(descriptors[0], true) == alternateCounts[0] &&
                       alternate->has_count_of_item(descriptors[1], true) == alternateCounts[1];
            });
        ASSERT_TRUE(refunded) << refunded.error().what();
        EXPECT_EQ(client->main_player(), main);
        for (std::size_t i = 0; i != edits.size(); ++i)
            EXPECT_EQ(main->has_count_of_item(descriptors[i], true), mainCounts[i]);
    });

const GameTestRegistration
    PICKUP_FENCE("CharacterSession", "ControlWaitsForAnonymousPickupGrant", [](GameTest& fixture) {
        CharacterSession session;
        auto started = session.start(fixture.root());
        ASSERT_TRUE(started) << started.error().what();
        auto& universe = *session.universe;
        auto client = universe.client();
        auto world = universe.world_client();
        auto main = client->main_player();
        auto alternateId = save_character(*client, "Character session pickup successor");
        ASSERT_TRUE(alternateId) << alternateId.error().what();
        auto added = run_request(universe, Operation::Add, *alternateId);
        ASSERT_TRUE(added) << added.error().what();
        auto alternate = secondary(*client, *alternateId);
        ASSERT_TRUE(alternate);
        auto pickup =
            ItemDescriptor::create("copperbar", 3, JsonObject{{"characterSessionPickup", true}});
        ASSERT_TRUE(pickup) << pickup.error().what();
        auto beforeMain = main->has_count_of_item(*pickup, true);
        auto beforeAlternate = alternate->has_count_of_item(*pickup, true);

        EntityId dropId = NULL_ENTITY_ID;
        // Hold collection, not the server clock, while the in-range drop replicates.
        ASSERT_TRUE(world->prepare_main_player_handoff());
        auto dropPosition = main->position();
        auto spawned =
            universe.server()
                ->execute_for_client(client->client_context()->connection_id(),
                                     [&](WorldServer& server, std::shared_ptr<Player>)
                                         -> std::expected<void, StarException> {
                                         auto drop = ItemDrop::create_randomized_drop(server.root(),
                                                                                      *pickup,
                                                                                      dropPosition);
                                         if (!drop)
                                             return std::unexpected(std::move(drop.error()));
                                         (*drop)->set_position(dropPosition);
                                         (*drop)->set_velocity({});
                                         if (auto placed = server.add_entity(*drop); !placed)
                                             return placed;
                                         dropId = (*drop)->entity_id();
                                         return {};
                                     });
        ASSERT_EQ(spawned, true);

        std::shared_ptr<ItemDrop> visible;
        auto ready = update_until(universe, "the authoritative drop available at the player", [&] {
            visible = as<ItemDrop>(world->entity(dropId));
            return visible && visible->pickup_available();
        });
        ASSERT_TRUE(ready) << ready.error().what();
        ASSERT_EQ(main->has_count_of_item(*pickup, true), beforeMain);
        world->cancel_main_player_handoff();

        // Stage a real pickup in the world without pumping the connection. No grant
        // can arrive before the next universe tick sends this request.
        auto collected = world->update(0.016f);
        ASSERT_TRUE(collected) << collected.error().what();
        ASSERT_FALSE(visible->pickup_available());
        ASSERT_TRUE(world->main_player_handoff_pending());
        ASSERT_EQ(main->has_count_of_item(*pickup, true), beforeMain);
        auto control = client->request_character(Operation::Control, *alternateId);
        auto requested = universe.update();
        ASSERT_TRUE(requested) << requested.error().what();
        EXPECT_EQ(control.status(), RpcPromiseStatus::Pending);
        EXPECT_EQ(client->main_player(), main);

        auto switched = update_until(universe, "the real pickup reply before transfer of control",
                                     [&] { return control.finished(); });
        ASSERT_TRUE(switched) << switched.error().what();
        auto result = completed(control);
        ASSERT_TRUE(result) << result.error().what();
        EXPECT_EQ(client->main_player(), alternate);
        EXPECT_EQ(main->has_count_of_item(*pickup, true), beforeMain + pickup->count());
        EXPECT_EQ(alternate->has_count_of_item(*pickup, true), beforeAlternate);
    });
}  // namespace
