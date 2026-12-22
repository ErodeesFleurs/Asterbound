module;
#include "gtest/gtest.h"

export module star.test_client_world;

import std;
import star.client_context;
import star.file;
import star.format;
import star.game_test;
import star.game_types;
import star.input;
import star.input_lua_bindings;
import star.json;
import star.lua;
import star.net_compatibility;
import star.net_packets;
import star.player;
import star.player_log;
import star.root;
import star.sky;
import star.statistics;
import star.string;
import star.test_universe;
import star.universe_client;
import star.uuid;
import star.vector;
import star.world_client;
import star.world_template;

export namespace Star {

// For tests that supply the authoritative packets themselves. Each test owns its
// input callbacks, player and client storage, but needs no server or warp.
class TestClientWorld {
public:
    explicit TestClientWorld(Root& root) : root_(root), directory_(root.random()) {}

    ~TestClientWorld() {
        if (world_) {
            auto closed = world_->close();
            EXPECT_TRUE(closed) << closed.error().what();
        }
    }

    [[nodiscard]] std::expected<void, StarException> start() {
        if (testing::AssertionResult directory = directory_; !directory)
            return std::unexpected(StarException(directory.message()));
        auto input = Input::create(root_);
        if (!input)
            return std::unexpected(std::move(input.error()));
        input_ = std::move(*input);
        // Refunds and quest scripts both deliver items through player pickup events.
        auto statistics = Statistics::create(root_, File::relative_to(*directory_, "statistics"));
        if (!statistics)
            return std::unexpected(std::move(statistics.error()));
        auto universe = UniverseClient::create(root_, {}, *statistics, *directory_);
        if (!universe)
            return std::unexpected(std::move(universe.error()));
        universe_ = std::move(*universe);
        auto callbacks = lua_bindings::make_input_callbacks(*input_);
        if (!callbacks)
            return std::unexpected(std::move(callbacks.error()));
        if (auto bound = universe_->set_lua_callbacks("input", *callbacks); !bound)
            return std::unexpected(std::move(bound.error()));

        auto player = create_test_player(root_);
        if (!player)
            return std::unexpected(std::move(player.error()));
        player_ = std::move(*player);
        player_->set_statistics(*statistics);
        player_->set_admin(true);
        player_->log().set_intro_complete(true);
        auto uuid = player_->uuid();
        if (!uuid)
            return std::unexpected(std::move(uuid.error()));
        auto context = ClientContext::create(root_.logger(), Uuid::nil(), *uuid,
                                             MIN_CLIENT_CONNECTION_ID, {});
        if (!context)
            return std::unexpected(std::move(context.error()));
        player_->set_client_context(*context);
        auto client = WorldClient::create(root_, player_, universe_->lua_root(), *universe_);
        if (!client)
            return std::unexpected(std::move(client.error()));
        world_ = std::move(*client);

        auto worldTemplate = WorldTemplate::create(root_, Vec2U{128, 128});
        if (!worldTemplate)
            return std::unexpected(std::move(worldTemplate.error()));
        auto data = (*worldTemplate)->store();
        if (!data)
            return std::unexpected(std::move(data.error()));
        auto sky = Sky::create(root_, (*worldTemplate)->sky_parameters(), false);
        if (!sky)
            return std::unexpected(std::move(sky.error()));
        auto update = (*sky)->write_update();
        if (!update)
            return std::unexpected(std::move(update.error()));
        auto packet = std::make_shared<WorldStartPacket>();
        packet->clientId = MIN_CLIENT_CONNECTION_ID;
        packet->localInterpolationMode = true;
        packet->templateData = std::move(*data);
        packet->skyData = std::move(update->first);
        packet->playerStart = packet->playerRespawn = {64, 64};
        packet->respawnInWorld = true;
        packet->worldProperties = JsonObject{};
        if (auto started = world_->handle_incoming_packets({packet}); !started)
            return std::unexpected(std::move(started.error()));
        if (!world_->in_world() || !player_->in_world() || world_->is_headless())
            return std::unexpected(StarException("WorldStart did not spawn the client player"));
        return {};
    }

    std::shared_ptr<WorldClient> const& world() const {
        return world_;
    }

    Player& player() const {
        return *player_;
    }

private:
    Root& root_;
    TestDirectory directory_;
    std::shared_ptr<Input> input_;
    std::shared_ptr<UniverseClient> universe_;
    std::shared_ptr<Player> player_;
    std::shared_ptr<WorldClient> world_;
};

}  // namespace Star
