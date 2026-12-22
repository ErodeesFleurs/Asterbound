module;
#include "gtest/gtest.h"

export module star.test_player_world;

import std;
import star.actor_movement_controller;
import star.client_context;
import star.entity;
import star.file;
import star.format;
import star.game_test;
import star.game_types;
import star.json;
import star.list;
import star.logging;
import star.movement_controller;
import star.player;
import star.player_factory;
import star.random;
import star.root;
import star.string;
import star.string_view;
import star.uuid;
import star.vector;
import star.world_server;

export namespace Star {

struct PlayerWorldContext {
    PlayerWorldContext() = default;
    PlayerWorldContext(PlayerWorldContext const&) = delete;
    PlayerWorldContext& operator=(PlayerWorldContext const&) = delete;

    ~PlayerWorldContext() {
        if (initialized)
            EXPECT_TRUE(registered ? world->remove_entity(player->entity_id(), false)
                                   : player->uninit());
        player.reset();
        client.reset();
        if (world)
            EXPECT_TRUE(world->close());
    }

    std::expected<void, StarException> init(Root& root, std::optional<Vec2F> indexedPosition = {}) {
        auto opened = File::ephemeral_file(root.random());
        if (!opened)
            return std::unexpected(std::move(opened.error()));
        auto created = WorldServer::create(root, Vec2U(2048, 2048), std::move(*opened));
        if (!created)
            return std::unexpected(std::move(created.error()));
        world = std::move(*created);
        world->set_spawning_enabled(false);
        auto acquired = root.content().get<PlayerFactory>();
        if (!acquired)
            return std::unexpected(std::move(acquired.error()));
        factory = std::move(*acquired);
        auto made = factory->create();
        if (!made)
            return std::unexpected(std::move(made.error()));
        player = std::move(*made);
        if (auto finalized = player->finalize_creation(); !finalized)
            return std::unexpected(std::move(finalized.error()));
        auto uuid = player->uuid();
        if (!uuid)
            return std::unexpected(std::move(uuid.error()));
        auto connected = ClientContext::create(root.logger(), Uuid(root.random()), *uuid, 1, {});
        if (!connected)
            return std::unexpected(std::move(connected.error()));
        client = std::move(*connected);
        player->set_client_context(client);
        if (indexedPosition)
            player->movement_controller().set_position(*indexedPosition);
        auto entered = indexedPosition ? world->add_entity(player)
                                       : player->init(*world, 100, EntityMode::Master);
        if (!entered)
            return std::unexpected(std::move(entered.error()));
        registered = indexedPosition.has_value();
        initialized = true;
        return player->refresh_humanoid();
    }

    std::shared_ptr<WorldServer> world;
    std::shared_ptr<PlayerFactory const> factory;
    std::shared_ptr<ClientContext> client;
    std::shared_ptr<Player> player;
    bool initialized = false;
    bool registered = false;
};

std::expected<std::unique_ptr<Root>, StarException>
headless_player_root(GameTest& fixture, String const& directory, JsonArray patches = {}) {
    auto overlay = File::relative_to(directory, "assets");
    // Standalone WorldServer fixtures have no client-only input callbacks.
    patches.push_back(
        JsonObject{{"op", "replace"}, {"path", "/genericScriptContexts"}, {"value", JsonObject{}}});
    auto encoded = Json(std::move(patches)).print_json();
    if (!encoded)
        return std::unexpected(std::move(encoded.error()));
    auto patch = File::write_file(*encoded, File::relative_to(overlay, "player.config.patch"));
    if (!patch)
        return std::unexpected(std::move(patch.error()));
    // Skip the vanilla tutorial, which automatically seats the player at a nearby object.
    auto quests = File::relative_to(overlay, "quests");
    if (auto made = File::create_directory(quests); !made)
        return std::unexpected(std::move(made.error()));
    auto initialQuests =
        File::write_file(String(R"([{"op":"replace","path":"/initialquests/human","value":[]}])"),
                         File::relative_to(quests, "quests.config.patch"));
    if (!initialQuests)
        return std::unexpected(std::move(initialQuests.error()));
    auto settings = fixture.root_settings();
    settings.assetSources.push_back(overlay);
    settings.storageDirectory = File::relative_to(directory, "storage");
    settings.runtimeConfigFile = {};
    settings.logDirectory = {};
    settings.logFile = {};
    settings.includeUGC = false;
    return Root::create(std::move(settings));
}

}  // namespace Star
