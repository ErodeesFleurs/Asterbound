#include "gtest/gtest.h"

import std;
import star.algorithm;
import star.casting;
import star.client_context;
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
import star.lua;
import star.lua_root;
import star.material_database;
import star.player;
import star.player_factory;
import star.player_log;
import star.player_storage;
import star.rect;
import star.root;
import star.rpc_promise;
import star.string;
import star.test_universe;
import star.tile_modification;
import star.universe_client;
import star.universe_client_lua_bindings;
import star.universe_server;
import star.uuid;
import star.vector;
import star.versioning_database;
import star.warping;
import star.world_client;
import star.world_client_state;
import star.world_server;

using namespace Star;

namespace {
using Operation = UniverseClient::CharacterOperation;

// Tick the actual client while the loopback server and its world thread run.
template <typename Predicate>
std::expected<void, StarException> update_until(TestUniverse& universe, char const* observation,
                                                Predicate ready) {
    auto const deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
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
    return update_until(universe, "the focused player at the warp destination", [&] {
        auto player = client->main_player();
        return universe.currentPlayerWorld() == destination && player && player->in_world() &&
               !player->is_teleporting();
    });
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
        if (auto arrived = update_until(*universe, "the initial login world",
                                        [&] {
                                            auto player = universe->client()->main_player();
                                            return player && player->in_world() &&
                                                   !player->is_teleporting() &&
                                                   !std::holds_alternative<std::monostate>(
                                                       universe->currentPlayerWorld());
                                        });
            !arrived)
            return arrived;
        if (universe->currentPlayerWorld() == WorldId(ship))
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
    auto factory = client.root().player_factory();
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
            return properties.get_string("characterSessionMarker", "");
        });
}

void expect_no_saved_character(TestUniverse const& universe, Uuid const& uuid) {
    auto storage = universe.client()->player_storage();
    EXPECT_FALSE(storage->player_snapshot(uuid));
    auto player_dir = File::relative_to(universe.storage_directory(), "player");
    auto files = File::directory_entries(player_dir);
    ASSERT_TRUE(files) << files.error().what();
    auto hex = uuid.hex();
    for (auto const& entry : *files)
        EXPECT_FALSE(entry.first.utf8().starts_with(hex.utf8())) << entry.first.utf8();
}

const GameTestRegistration create_temporary(
    "CharacterSession", "CreateTemporaryReplicatesAndDiscardsWithoutSaving", [](GameTest& fixture) {
        CharacterSession session;
        auto started = session.start(fixture.root());
        ASSERT_TRUE(started) << started.error().what();
        auto& universe = *session.universe;
        auto client = universe.client();
        auto original = client->main_player();
        auto original_uuid = client->client_context()->player_uuid();
        auto saved_count = client->player_storage()->player_count();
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
        ASSERT_TRUE(context->set_path("originalUuid", original_uuid.hex()));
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
        EXPECT_EQ(temporary->get_generic_property("characterSessionRole").get_bool("enabled"),
                  true);
        auto created_identity = temporary->identity().to_json();
        ASSERT_TRUE(created_identity) << created_identity.error().what();
        EXPECT_EQ(*created_identity, *identity);
        auto entity_id = temporary->entity_id();
        auto replicated =
            wait_for_server(universe, "the temporary Player slave",
                            [&](WorldServer& world, Player& selected) {
                                return selected.entity_id() == original->entity_id() &&
                                       has_server_replica(world, entity_id, *id);
                            });
        ASSERT_TRUE(replicated) << replicated.error().what();

        auto removed = run_request(universe, Operation::Remove, *id);
        ASSERT_TRUE(removed) << removed.error().what();
        EXPECT_EQ(removed->get_bool("temporary"), true);
        EXPECT_EQ(removed->get_bool("loaded"), false);
        EXPECT_EQ(removed->get_bool("inWorld"), false);
        EXPECT_EQ(context->eval<bool>("return state(first:result().uuid) == nil and "
                                      "state(second:result().uuid).temporary"),
                  true);
        EXPECT_FALSE(temporary->in_world());
        EXPECT_EQ(client->player_storage()->player_count(), saved_count);
        expect_no_saved_character(universe, *id);
        auto despawned =
            wait_for_server(universe, "temporary Player removal",
                            [&](WorldServer& world, Player&) { return !world.entity(entity_id); });
        ASSERT_TRUE(despawned) << despawned.error().what();
    });

const GameTestRegistration control_temporary(
    "CharacterSession", "TemporaryControlWarpAndDisconnectNeverPersistTemporaryPlayer",
    [](GameTest& fixture) {
        CharacterSession session;
        auto started = session.start(fixture.root());
        ASSERT_TRUE(started) << started.error().what();
        auto& universe = *session.universe;
        auto client = universe.client();
        auto original = client->main_player();
        auto original_uuid = client->client_context()->player_uuid();
        auto storage = client->player_storage();
        auto saved_count = storage->player_count();
        auto order = storage->get_metadata("order");
        auto metadata_path = File::relative_to(universe.storage_directory(), "player/metadata");
        auto metadata = File::read_file_string(metadata_path);
        ASSERT_TRUE(metadata) << metadata.error().what();
        auto identity = original->identity().to_json();
        ASSERT_TRUE(identity) << identity.error().what();
        auto creating = client->request_create_character(*identity);
        auto settled = update_until(universe, "the temporary character to control",
                                    [&] { return creating.finished(); });
        ASSERT_TRUE(settled) << settled.error().what();
        auto created = completed(creating);
        ASSERT_TRUE(created) << created.error().what();
        auto id = created->get_string("uuid").and_then(
            [](String const& hex) { return Uuid::from_hex(hex.utf8()); });
        ASSERT_TRUE(id) << id.error().what();
        auto temporary = secondary(*client, *id);
        ASSERT_TRUE(temporary);
        auto controlled = run_request(universe, Operation::Control, *id);
        ASSERT_TRUE(controlled) << controlled.error().what();
        EXPECT_EQ(controlled->get_bool("controlled"), true);
        EXPECT_EQ(controlled->get_bool("temporary"), true);
        EXPECT_EQ(client->main_player(), temporary);
        EXPECT_EQ(client->client_context()->player_uuid(), original_uuid);
        EXPECT_EQ(client->switch_player(original_uuid), true);
        EXPECT_EQ(client->main_player(), original);
        EXPECT_EQ(secondary(*client, *id), temporary);
        controlled = run_request(universe, Operation::Control, *id);
        ASSERT_TRUE(controlled) << controlled.error().what();
        auto skipped = storage->save_player(*temporary);
        ASSERT_TRUE(skipped) << skipped.error().what();
        EXPECT_TRUE(skipped->is_null());
        auto original_save = storage->get_player_data(original_uuid);
        ASSERT_TRUE(original_save) << original_save.error().what();
        EXPECT_FALSE(temporary->disk_load(*original_save));
        EXPECT_EQ(temporary->uuid(), *id);

        auto arrival = warp_to(universe, InstanceWorldId("outpost"));
        ASSERT_TRUE(arrival) << arrival.error().what();
        EXPECT_EQ(client->main_player(), temporary);
        EXPECT_TRUE(temporary->is_temporary());
        expect_no_saved_character(universe, *id);
        original->set_generic_property("characterSessionMarker", "persistent while secondary");
        auto closed_world = universe.worldClient();
        auto cancelled = client->request_create_character(*identity);
        auto disconnected = client->disconnect();
        ASSERT_TRUE(disconnected) << disconnected.error().what();
        EXPECT_EQ(cancelled.status(), RpcPromiseStatus::Cancelled);
        EXPECT_FALSE(client->main_player());
        EXPECT_TRUE(client->secondary_players().empty());
        EXPECT_FALSE(temporary->in_world());
        EXPECT_FALSE(client->set_main_player(temporary));
        std::weak_ptr<Player> retired = temporary;
        temporary.reset();
        EXPECT_TRUE(retired.expired());
        EXPECT_FALSE(closed_world->in_world());
        EXPECT_EQ(storage->player_count(), saved_count);
        EXPECT_EQ(storage->get_metadata("order"), order);
        auto stored_metadata = File::read_file_string(metadata_path);
        ASSERT_TRUE(stored_metadata) << stored_metadata.error().what();
        EXPECT_EQ(*stored_metadata, *metadata);
        EXPECT_EQ(saved_marker(universe, original_uuid), String("persistent while secondary"));
        expect_no_saved_character(universe, *id);
    });

const GameTestRegistration add_control_remove(
    "CharacterSession", "AddControlRemoveReplicatesAndPersistsIndependently",
    [](GameTest& fixture) {
        CharacterSession session;
        auto started = session.start(fixture.root());
        ASSERT_TRUE(started) << started.error().what();
        auto& universe = *session.universe;
        auto client = universe.client();
        auto context = client->client_context();
        auto original_uuid = context->player_uuid();
        auto original = client->main_player();
        auto original_entity = original->entity_id();
        auto alternate_uuid = save_character(*client, "Character session alternate");
        ASSERT_TRUE(alternate_uuid) << alternate_uuid.error().what();

        auto add = client->request_character(Operation::Add, *alternate_uuid);
        EXPECT_EQ(add.status(), RpcPromiseStatus::Pending);
        EXPECT_FALSE(secondary(*client, *alternate_uuid));
        auto settled = update_until(universe, "the add request", [&] { return add.finished(); });
        ASSERT_TRUE(settled) << settled.error().what();
        auto added = completed(add);
        ASSERT_TRUE(added) << added.error().what();
        auto alternate = secondary(*client, *alternate_uuid);
        ASSERT_TRUE(alternate);
        auto alternate_entity = alternate->entity_id();
        EXPECT_EQ(added->get_int("entityId"), alternate_entity);
        EXPECT_NE(alternate_entity, original_entity);
        EXPECT_TRUE(alternate->is_master());
        EXPECT_EQ(universe.worldClient()->entity(alternate_entity), alternate);
        auto replicated =
            wait_for_server(universe, "the alternate slave beside the original",
                            [&](WorldServer& world, Player& focused) {
                                return focused.entity_id() == original_entity &&
                                       has_server_replica(world, alternate_entity, *alternate_uuid);
                            });
        ASSERT_TRUE(replicated) << replicated.error().what();

        alternate->set_generic_property("characterSessionMarker", "alternate edit");
        auto controlled = run_request(universe, Operation::Control, *alternate_uuid);
        ASSERT_TRUE(controlled) << controlled.error().what();
        EXPECT_EQ(controlled->get_bool("controlled"), true);
        EXPECT_EQ(client->main_player(), alternate);
        EXPECT_EQ(secondary(*client, original_uuid), original);
        EXPECT_EQ(universe.worldClient()->client_state().player_id(), alternate_entity);
        EXPECT_EQ(client->client_context(), context);
        EXPECT_EQ(context->player_uuid(), original_uuid);
        EXPECT_EQ(universe.server()->uuid_for_client(context->connection_id()), original_uuid);
        EXPECT_TRUE(client->player_on_own_ship());
        auto focused =
            wait_for_server(universe, "the server selecting the alternate entity",
                            [&](WorldServer& world, Player& selected) {
                                return selected.entity_id() == alternate_entity &&
                                       has_server_replica(world, original_entity, original_uuid);
                            });
        ASSERT_TRUE(focused) << focused.error().what();

        auto reject = client->request_character(Operation::Remove, *alternate_uuid);
        settled = update_until(universe, "the rejected removal", [&] { return reject.finished(); });
        ASSERT_TRUE(settled) << settled.error().what();
        EXPECT_EQ(reject.status(), RpcPromiseStatus::Failed);
        EXPECT_EQ(client->main_player(), alternate);
        EXPECT_EQ(universe.worldClient()->entity(alternate_entity), alternate);

        // This edit was made after Control persisted both characters. Removal must
        // publish the newer state to the original save, not the focused save.
        original->set_generic_property("characterSessionMarker", "original edit after control");
        auto removed = run_request(universe, Operation::Remove, original_uuid);
        ASSERT_TRUE(removed) << removed.error().what();
        EXPECT_FALSE(original->in_world());
        EXPECT_FALSE(universe.worldClient()->entity(original_entity));
        auto despawned = wait_for_server(universe, "the server removing only the original entity",
                                         [&](WorldServer& world, Player& selected) {
                                             return selected.entity_id() == alternate_entity &&
                                                    !world.entity(original_entity);
                                         });
        ASSERT_TRUE(despawned) << despawned.error().what();

        EXPECT_EQ(saved_marker(universe, original_uuid), String("original edit after control"));
        EXPECT_EQ(saved_marker(universe, *alternate_uuid), String("alternate edit"));
    });

const GameTestRegistration replace_current(
    "CharacterSession", "ReplaceRetainsTheOtherLiveCharacter", [](GameTest& fixture) {
        CharacterSession session;
        auto started = session.start(fixture.root());
        ASSERT_TRUE(started) << started.error().what();
        auto& universe = *session.universe;
        auto client = universe.client();
        auto original = client->main_player();
        auto original_entity = original->entity_id();
        auto retained_uuid = save_character(*client, "Character session retained");
        ASSERT_TRUE(retained_uuid) << retained_uuid.error().what();
        auto replacement_uuid = save_character(*client, "Character session replacement");
        ASSERT_TRUE(replacement_uuid) << replacement_uuid.error().what();
        auto added = run_request(universe, Operation::Add, *retained_uuid);
        ASSERT_TRUE(added) << added.error().what();
        auto retained = secondary(*client, *retained_uuid);
        ASSERT_TRUE(retained);
        auto retained_entity = retained->entity_id();
        auto retained_epoch = retained->presentation_epoch();

        auto replaced = run_request(universe, Operation::Replace, *replacement_uuid);
        ASSERT_TRUE(replaced) << replaced.error().what();
        auto replacement = client->main_player();
        ASSERT_TRUE(replacement);
        EXPECT_EQ(replacement->uuid(), *replacement_uuid);
        EXPECT_FALSE(original->in_world());
        EXPECT_EQ(secondary(*client, *retained_uuid), retained);
        EXPECT_EQ(retained->presentation_epoch(), retained_epoch);
        EXPECT_EQ(universe.worldClient()->entity(retained_entity), retained);
        EXPECT_EQ(universe.worldClient()->client_state().player_id(), replacement->entity_id());
        auto replacement_entity = replacement->entity_id();
        auto replicated =
            wait_for_server(universe, "the replacement and retained server entities",
                            [&](WorldServer& world, Player& focused) {
                                return focused.entity_id() == replacement_entity &&
                                       focused.uuid() == *replacement_uuid &&
                                       has_server_replica(world, retained_entity, *retained_uuid) &&
                                       !world.entity(original_entity);
                            });
        EXPECT_TRUE(replicated) << replicated.error().what();
    });

const GameTestRegistration replace_save_failure(
    "CharacterSession", "ReplaceSaveFailureKeepsFocusAndAllowsRetry", [](GameTest& fixture) {
        CharacterSession session;
        auto started = session.start(fixture.root());
        ASSERT_TRUE(started) << started.error().what();
        auto& universe = *session.universe;
        auto client = universe.client();
        auto original = client->main_player();
        auto original_uuid = client->client_context()->player_uuid();
        auto original_entity = original->entity_id();
        auto candidate = save_character(*client, "Character session retry candidate");
        ASSERT_TRUE(candidate) << candidate.error().what();

        {
            auto directory = File::relative_to(universe.storage_directory(), "player");
            auto stage = File::relative_to(directory, original_uuid.hex() + ".player.new");
            bool collision_created = false;
            auto cleanup = make_scope_exit([&] {
                client->player_reload_pre_callback() = {};
                if (collision_created)
                    EXPECT_TRUE(File::remove(stage));
            });
            // Inject after the periodic autosave and the initial preflight writes.
            // A real UI can mutate the outgoing player here by settling its cursor item.
            client->player_reload_pre_callback() = [&](bool) -> std::expected<void, StarException> {
                auto occupied = File::write_file(String("owned staging collision"), stage);
                if (!occupied)
                    return std::unexpected(std::move(occupied.error()));
                collision_created = true;
                original->set_generic_property("characterSessionMarker", "edit at cutover");
                return {};
            };
            auto request = client->request_character(Operation::Replace, *candidate);
            auto settled = update_until(universe, "the failed replacement",
                                        [&] { return request.finished(); });
            ASSERT_TRUE(settled) << settled.error().what();
            ASSERT_TRUE(collision_created) << "The replacement must reach the post-UI save";
            EXPECT_EQ(request.status(), RpcPromiseStatus::Failed);
            EXPECT_EQ(File::read_file_string(stage), String("owned staging collision"));
            EXPECT_EQ(saved_marker(universe, original_uuid), String(""));
            EXPECT_EQ(client->main_player(), original);
            EXPECT_EQ(universe.worldClient()->client_state().player_id(), original_entity);
            EXPECT_EQ(universe.worldClient()->entity(original_entity), original);
            EXPECT_FALSE(secondary(*client, *candidate));
        }

        auto retried = run_request(universe, Operation::Replace, *candidate);
        ASSERT_TRUE(retried) << retried.error().what();
        EXPECT_EQ(client->main_player()->uuid(), *candidate);
        EXPECT_FALSE(original->in_world());
        EXPECT_EQ(saved_marker(universe, original_uuid), String("edit at cutover"));
    });

const GameTestRegistration reconnect_save_failure(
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

const GameTestRegistration death_warp(
    "CharacterSession", "DeadSecondaryCannotTakeControlAndRevivesOnOwnShip", [](GameTest& fixture) {
        CharacterSession session;
        auto started = session.start(fixture.root());
        ASSERT_TRUE(started) << started.error().what();
        auto& universe = *session.universe;
        auto client = universe.client();
        auto original = client->main_player();
        auto ship = universe.currentPlayerWorld();
        auto alternate_uuid = save_character(*client, "Character session revived");
        ASSERT_TRUE(alternate_uuid) << alternate_uuid.error().what();
        auto added = run_request(universe, Operation::Add, *alternate_uuid);
        ASSERT_TRUE(added) << added.error().what();
        auto alternate = secondary(*client, *alternate_uuid);
        ASSERT_TRUE(alternate);
        auto ship_epoch = alternate->presentation_epoch();

        auto departure = warp_to(universe, InstanceWorldId("outpost"));
        ASSERT_TRUE(departure) << departure.error().what();
        auto world = universe.worldClient();
        ASSERT_EQ(secondary(*client, *alternate_uuid), alternate);
        ASSERT_TRUE(alternate->in_world());
        EXPECT_GT(alternate->presentation_epoch(), ship_epoch);
        EXPECT_EQ(world->entity(alternate->entity_id()), alternate);
        // Pin this destination's death rule rather than relying on patched assets.
        world->set_respawn_in_world(false);
        auto killed = alternate->kill();
        ASSERT_TRUE(killed) << killed.error().what();
        auto control = client->request_character(Operation::Control, *alternate_uuid);
        auto settled = update_until(universe, "the rejected dead-character control",
                                    [&] { return control.finished(); });
        ASSERT_TRUE(settled) << settled.error().what();
        EXPECT_EQ(control.status(), RpcPromiseStatus::Failed);
        EXPECT_EQ(client->main_player(), original);
        EXPECT_EQ(world->client_state().player_id(), original->entity_id());
        ASSERT_TRUE(alternate->is_dead());
        ASSERT_FALSE(alternate->in_world());
        auto dead_epoch = alternate->presentation_epoch();

        auto returned = warp_to(universe, ship);
        ASSERT_TRUE(returned) << returned.error().what();
        auto revived = update_until(universe, "the secondary reviving on the ship",
                                    [&] { return alternate->in_world() && !alternate->is_dead(); });
        ASSERT_TRUE(revived) << revived.error().what();
        EXPECT_EQ(secondary(*client, *alternate_uuid), alternate);
        EXPECT_GT(alternate->presentation_epoch(), dead_epoch);
        EXPECT_TRUE(alternate->is_master());
        EXPECT_EQ(universe.worldClient()->entity(alternate->entity_id()), alternate);
        auto retried = run_request(universe, Operation::Control, *alternate_uuid);
        ASSERT_TRUE(retried) << retried.error().what();
        EXPECT_EQ(client->main_player(), alternate);
    });

const GameTestRegistration lua_requests(
    "CharacterSession", "LuaPromisesRejectInvalidOrExpiredRequestsAndAllowRetry",
    [](GameTest& fixture) {
        CharacterSession session;
        auto started = session.start(fixture.root());
        ASSERT_TRUE(started) << started.error().what();
        auto& universe = *session.universe;
        auto client = universe.client();
        auto original = client->main_player();
        auto original_uuid = client->client_context()->player_uuid();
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
        EXPECT_EQ(universe.worldClient()->client_state().player_id(), original->entity_id());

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

        auto pending = client->request_character(Operation::Control, original_uuid);
        EXPECT_EQ(pending.status(), RpcPromiseStatus::Pending);
        auto disconnected = client->disconnect();
        ASSERT_TRUE(disconnected) << disconnected.error().what();
        EXPECT_EQ(pending.status(), RpcPromiseStatus::Cancelled);
        EXPECT_FALSE(client->main_player());
        EXPECT_FALSE(original->in_world());
        EXPECT_FALSE(alternate->in_world());
    });

const GameTestRegistration owned_refunds(
    "CharacterSession", "RejectedTileEditsRefundSecondaryWhoPaid", [](GameTest& fixture) {
        CharacterSession session;
        auto started = session.start(fixture.root());
        ASSERT_TRUE(started) << started.error().what();
        auto& universe = *session.universe;
        auto client = universe.client();
        auto world = universe.worldClient();
        auto main = client->main_player();
        auto alternate_id = save_character(*client, "Character session placement owner");
        ASSERT_TRUE(alternate_id) << alternate_id.error().what();
        auto added = run_request(universe, Operation::Add, *alternate_id);
        ASSERT_TRUE(added) << added.error().what();
        auto alternate = secondary(*client, *alternate_id);
        ASSERT_TRUE(alternate);

        auto materials = fixture.root().material_database();
        auto liquids = fixture.root().liquids_database();
        auto items = fixture.root().item_database();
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
        std::array<std::uint64_t, 2> main_counts;
        std::array<std::uint64_t, 2> alternate_counts;
        for (std::size_t i = 0; i != edits.size(); ++i) {
            auto marked =
                descriptors[i].apply_parameters({{"characterSessionRefund", "exact descriptor"}});
            ASSERT_TRUE(marked) << marked.error().what();
            descriptors[i] = std::move(*marked);
            main_counts[i] = main->has_count_of_item(descriptors[i], true);
            ASSERT_TRUE(alternate->give_item(descriptors[i]));
            alternate_counts[i] = alternate->has_count_of_item(descriptors[i], true);
            ASSERT_GE(alternate_counts[i], 1u);

            auto item = (*items)->item(descriptors[i]);
            ASSERT_TRUE(item) << item.error().what();
            auto submitted = world->apply_tile_modifications({{*positions[i], edits[i]}}, true,
                                                             alternate->entity_id(), **item);
            ASSERT_TRUE(submitted) << submitted.error().what();
            ASSERT_TRUE(submitted->empty());
            auto paid = alternate->take_item(descriptors[i], false, true);
            ASSERT_TRUE(paid) << paid.error().what();
            ASSERT_EQ(paid->count(), 1u);
            ASSERT_EQ(alternate->has_count_of_item(descriptors[i], true), alternate_counts[i] - 1);
        }

        // Reject both real requests on the server before the client sends its
        // optimistic batch. The results must travel back through the packet stream.
        constexpr DungeonId protected_area = 59;
        auto protected_tiles =
            universe.server()
                ->execute_for_client(client->client_context()->connection_id(),
                                     [&](WorldServer& server, std::shared_ptr<Player>)
                                         -> std::expected<void, StarException> {
                                         server.set_tile_protection_enabled(true);
                                         if (auto enabled =
                                                 server.set_tile_protection(protected_area, true);
                                             !enabled)
                                             return enabled;
                                         for (auto const& pos : positions) {
                                             if (auto set =
                                                     server.set_dungeon_id(RectI::with_size(*pos,
                                                                                            {1, 1}),
                                                                           protected_area);
                                                 !set)
                                                 return set;
                                             if (!server.is_tile_protected(*pos))
                                                 return std::unexpected(
                                                     StarException("Placement fixture tile was not "
                                                                   "loaded on the server"));
                                         }
                                         return {};
                                     });
        ASSERT_EQ(protected_tiles, true);

        auto refunded =
            update_until(universe, "server rejection refunding both exact descriptors", [&] {
                return alternate->has_count_of_item(descriptors[0], true) == alternate_counts[0] &&
                       alternate->has_count_of_item(descriptors[1], true) == alternate_counts[1];
            });
        ASSERT_TRUE(refunded) << refunded.error().what();
        EXPECT_EQ(client->main_player(), main);
        for (std::size_t i = 0; i != edits.size(); ++i)
            EXPECT_EQ(main->has_count_of_item(descriptors[i], true), main_counts[i]);
    });

const GameTestRegistration
    pickup_fence("CharacterSession", "ControlWaitsForAnonymousPickupGrant", [](GameTest& fixture) {
        CharacterSession session;
        auto started = session.start(fixture.root());
        ASSERT_TRUE(started) << started.error().what();
        auto& universe = *session.universe;
        auto client = universe.client();
        auto world = universe.worldClient();
        auto main = client->main_player();
        auto alternate_id = save_character(*client, "Character session pickup successor");
        ASSERT_TRUE(alternate_id) << alternate_id.error().what();
        auto added = run_request(universe, Operation::Add, *alternate_id);
        ASSERT_TRUE(added) << added.error().what();
        auto alternate = secondary(*client, *alternate_id);
        ASSERT_TRUE(alternate);
        auto pickup =
            ItemDescriptor::create("copperbar", 3, JsonObject{{"characterSessionPickup", true}});
        ASSERT_TRUE(pickup) << pickup.error().what();
        auto before_main = main->has_count_of_item(*pickup, true);
        auto before_alternate = alternate->has_count_of_item(*pickup, true);

        EntityId drop_id = NULL_ENTITY_ID;
        auto drop_position = main->position() + Vec2F(16, 0);
        auto spawned =
            universe.server()
                ->execute_for_client(client->client_context()->connection_id(),
                                     [&](WorldServer& server, std::shared_ptr<Player>)
                                         -> std::expected<void, StarException> {
                                         auto drop =
                                             ItemDrop::create_randomized_drop(server.root(),
                                                                              *pickup,
                                                                              drop_position);
                                         if (!drop)
                                             return std::unexpected(std::move(drop.error()));
                                         (*drop)->set_position(drop_position);
                                         (*drop)->set_velocity({});
                                         if (auto placed = server.add_entity(*drop); !placed)
                                             return placed;
                                         drop_id = (*drop)->entity_id();
                                         return {};
                                     });
        ASSERT_EQ(spawned, true);

        std::shared_ptr<ItemDrop> visible;
        auto ready =
            update_until(universe, "the authoritative drop available outside pickup radius", [&] {
                visible = as<ItemDrop>(world->entity(drop_id));
                return visible && visible->pickup_available();
            });
        ASSERT_TRUE(ready) << ready.error().what();
        ASSERT_EQ(main->has_count_of_item(*pickup, true), before_main);
        auto feet = main->feet_offset();
        ASSERT_TRUE(feet) << feet.error().what();
        ASSERT_TRUE(main->move_to(visible->position() + *feet));

        // The local tick queues pickup before processing the control request. The
        // real server cannot have replied before that tick's receive phase.
        auto control = client->request_character(Operation::Control, *alternate_id);
        auto requested = universe.update();
        ASSERT_TRUE(requested) << requested.error().what();
        ASSERT_FALSE(visible->pickup_available());
        EXPECT_EQ(control.status(), RpcPromiseStatus::Pending);
        EXPECT_EQ(client->main_player(), main);

        auto switched = update_until(universe, "the real pickup reply before transfer of control",
                                     [&] { return control.finished(); });
        ASSERT_TRUE(switched) << switched.error().what();
        auto result = completed(control);
        ASSERT_TRUE(result) << result.error().what();
        EXPECT_EQ(client->main_player(), alternate);
        EXPECT_EQ(main->has_count_of_item(*pickup, true), before_main + pickup->count());
        EXPECT_EQ(alternate->has_count_of_item(*pickup, true), before_alternate);
    });
}  // namespace
