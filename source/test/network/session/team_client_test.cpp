#include "gtest/gtest.h"

import std;
import star.algorithm;
import star.assets;
import star.byte_array;
import star.configuration;
import star.client_context;
import star.data_stream_devices;
import star.file;
import star.format;
import star.game_types;
import star.game_test;
import star.json;
import star.json_rpc;
import star.list;
import star.logging;
import star.lua;
import star.lua_converters;
import star.lua_root;
import star.map;
import star.player;
import star.player_lua_bindings;
import star.root;
import star.test_universe;
import star.string;
import star.team_client;
import star.team_client_lua_bindings;
import star.team_manager;
import star.uuid;

using namespace Star;

namespace {

std::expected<Json, StarException> invoke_team(JsonRpcHandlers const& handlers,
                                               String const& method, Json const& args) {
    auto handler = handlers.find_ref(method);
    if (!handler)
        return std::unexpected(StarException("Missing team handler in fixture", false));
    return handler->get()(args);
}

std::expected<List<Json>, StarException> take_requests(ClientContext& context) {
    auto packet = context.write_update();
    if (!packet)
        return std::unexpected(std::move(packet.error()));
    List<Json> messages;
    if (!packet->empty()) {
        DataStreamExternalBuffer stream(packet->span());
        if (auto read = stream.read_container(messages); !read)
            return std::unexpected(std::move(read.error()));
    }
    return messages;
}

std::expected<void, StarException> reply_to(JsonRpc& rpc, Json const& request, Json result) {
    auto id = request.get("id");
    if (!id)
        return std::unexpected(std::move(id.error()));
    auto packet = DataStreamBuffer::serialize_container(
        List<Json>{JsonObject{{"command", "response"},
                              {"id", std::move(*id)},
                              {"result", std::move(result)}}});
    if (!packet)
        return std::unexpected(std::move(packet.error()));
    return rpc.receive(packet->span());
}

std::expected<std::unique_ptr<Root>, StarException>
team_root(GameTest& fixture, String const& directory, String const& intervalPatch = {}) {
    auto settings = fixture.root_settings();
    if (!intervalPatch.empty()) {
        auto overlay = File::relative_to(directory, "assets");
        if (auto made = File::create_directories(overlay); !made)
            return std::unexpected(std::move(made.error()));
        auto path = File::relative_to(overlay, "interface.config.patch");
        if (auto written = File::write_file(intervalPatch, path); !written)
            return std::unexpected(std::move(written.error()));
        settings.assetSources.push_back(std::move(overlay));
    }
    settings.storageDirectory = File::relative_to(directory, "storage");
    settings.runtimeConfigFile = {};
    settings.logDirectory = {};
    settings.logFile = {};
    settings.includeUGC = false;
    return Root::create(std::move(settings));
}

std::expected<std::shared_ptr<TeamManager>, StarException>
server_team_manager(Root& root, double invitationTimeout = 1e12) {
    auto config = root.configuration();
    if (!config)
        return std::unexpected(std::move(config.error()));
    if (auto result = (*config)->set("maxTeamSize", 3); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = (*config)->set("teamInvitationTimeout", invitationTimeout); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = (*config)->set("security", JsonObject{{"secureTeams", true}}); !result)
        return std::unexpected(std::move(result.error()));
    return TeamManager::create(root);
}

struct TeamRpcPlayer {
    TeamRpcPlayer(TeamManager& manager, Root& root, String name)
        : uuid(root.random()),
          name(std::move(name)),
          handlers(manager.authenticated_rpc_handlers(uuid)) {}

    auto call(String const& method, Json const& args) const {
        return invoke_team(handlers, method, args);
    }

    auto fetch() const {
        return call("team.fetchTeamStatus", JsonObject{{"playerUuid", uuid.hex()}});
    }

    auto invite(TeamRpcPlayer const& invitee) const {
        return call("team.invite", JsonObject{{"inviterUuid", uuid.hex()},
                                              {"inviterName", name},
                                              {"inviteeName", invitee.name}});
    }

    auto poll() const {
        return call("team.pollInvitation", JsonObject{{"playerUuid", uuid.hex()}});
    }

    auto accept(TeamRpcPlayer const& inviter) const {
        return call("team.acceptInvitation",
                    JsonObject{{"inviterUuid", inviter.uuid.hex()}, {"inviteeUuid", uuid.hex()}});
    }

    Uuid uuid;
    String name;
    JsonRpcHandlers handlers;
};

void connect_team_players(
    TeamManager& manager,
    std::initializer_list<std::reference_wrapper<TeamRpcPlayer const>> players) {
    StringMap<List<Uuid>> connected;
    for (auto const& player : players)
        connected[player.get().name] = {player.get().uuid};
    manager.set_connected_players(std::move(connected));
}

void expect_team_reply(std::expected<Json, StarException> result, Json const& expected) {
    ASSERT_TRUE(result) << result.error().what();
    EXPECT_EQ(*result, expected);
}

void send_team_invitation(TeamRpcPlayer const& inviter, TeamRpcPlayer const& invitee) {
    expect_team_reply(inviter.invite(invitee),
                      JsonArray{JsonArray{invitee.name, invitee.uuid.hex()}});
}

void receive_team_invitation(TeamRpcPlayer const& invitee, TeamRpcPlayer const& inviter) {
    expect_team_reply(invitee.poll(), JsonObject{{"inviterUuid", inviter.uuid.hex()},
                                                 {"inviterName", inviter.name}});
}

void join_team(TeamRpcPlayer const& inviter, TeamRpcPlayer const& invitee) {
    send_team_invitation(inviter, invitee);
    receive_team_invitation(invitee, inviter);
    expect_team_reply(invitee.accept(inviter), {});
}

Json line_portrait(double width) {
    return JsonObject{{"line", JsonArray{JsonArray{0, 0}, JsonArray{2, 3}}}, {"width", width}};
}

const GameTestRegistration TEAM_POLL_CADENCE(
    "TeamClientTest", "SoloRepliesAndDelayedInvitationsRespectPollingGates", [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        // Expired from the initial zero timestamp, but not during these immediate exchanges.
        auto elapsed = std::chrono::steady_clock::now().time_since_epoch();
        auto interval = std::chrono::duration<double>(elapsed).count() / 2;
        auto patch = Star::format(R"([
          {{"op":"replace","path":"/invitationPollInterval","value":{0}}},
          {{"op":"replace","path":"/fullUpdateInterval","value":{0}}}
        ])",
                                  interval);
        auto root = team_root(fixture, *directory, patch);
        ASSERT_TRUE(root);
        Uuid player((*root)->random());
        auto context =
            ClientContext::create((*root)->logger(), Uuid((*root)->random()), player, 1, {});
        ASSERT_TRUE(context);
        auto rpc = std::static_pointer_cast<JsonRpc>((*context)->rpc_interface());
        auto manager = TeamManager::create(**root);
        ASSERT_TRUE(manager);
        auto handlers = (*manager)->authenticated_rpc_handlers(player);
        TeamClient team(**root, {}, *context);
        unsigned fetches = 0;
        unsigned polls = 0;
        for (unsigned i = 0; i != 12; ++i) {
            ASSERT_TRUE(team.update());
            auto requests = take_requests(**context);
            ASSERT_TRUE(requests);
            for (auto const& request : *requests) {
                auto method = request.get<String>("handler");
                auto args = request.get("arguments");
                ASSERT_TRUE(method && args);
                if (*method == "team.fetchTeamStatus")
                    ++fetches;
                else if (*method == "team.pollInvitation")
                    ++polls;
                else
                    FAIL() << "Unexpected solo RPC";
                auto result = invoke_team(handlers, *method, *args);
                ASSERT_TRUE(result);
                ASSERT_TRUE(reply_to(*rpc, request, std::move(*result)));
            }
        }
        EXPECT_EQ(fetches, 1u);
        EXPECT_EQ(polls, 1u);

        // A force can make the interval due but must not duplicate a destructive poll.
        List<Json> delayed;
        for (unsigned i = 0; i != 12; ++i) {
            team.force_update();
            ASSERT_TRUE(team.update());
            auto requests = take_requests(**context);
            ASSERT_TRUE(requests);
            for (auto const& request : *requests) {
                if (request.get<String>("handler") == "team.pollInvitation")
                    delayed.push_back(request);
            }
        }
        ASSERT_EQ(delayed.size(), 1u);
        Uuid inviter((*root)->random());
        ASSERT_TRUE(reply_to(*rpc, delayed.front(),
                             JsonObject{{"inviterUuid", inviter.hex()}, {"inviterName", "peer"}}));
        ASSERT_TRUE(team.update());
        ASSERT_TRUE(team.has_invitation_pending());
        EXPECT_EQ(team.pull_invitation(), std::make_pair(inviter, String("peer")));
        team.force_update();
        ASSERT_TRUE(team.update());
        auto next = take_requests(**context);
        ASSERT_TRUE(next);
        ASSERT_EQ(next->size(), 1u);
        EXPECT_EQ(next->front().get<String>("handler"), "team.pollInvitation");

        // A legacy server can relay rich text verbatim. Both painter prefixes
        // must be gone before Lua can consume the invitation.
        ASSERT_TRUE(reply_to(*rpc, next->front(),
                             JsonObject{{"inviterUuid", inviter.hex()},
                                        {"inviterName", "^directives=?scale=2;小"
                                                        "\x1b"
                                                        "backdirectives=?scale=2;星"}}));
        ASSERT_TRUE(team.update());
        ASSERT_TRUE(team.has_invitation_pending());
        auto engine = LuaEngine::create();
        ASSERT_TRUE(engine);
        auto script = (*engine)->create_context();
        auto callbacks = lua_bindings::make_team_client_callbacks(team);
        ASSERT_TRUE(script && callbacks && script->set_callbacks("team", *callbacks));
        ASSERT_TRUE(script->set("inviter", inviter.hex()));
        auto pulled = script->eval<void>(R"LUA(
            assert(team.currentTeam() == nil and not team.isMemberOfTeam())
            assert(not team.isTeamLeader() and not team.isTeamLeader(inviter))
            assert(not pcall(team.acceptInvitation, "invalid"))
            assert(not pcall(team.memberPortrait, "invalid", 1))
            assert(team.hasInvitationPending())
            local invite = team.pullInvitation()
            assert(invite.uuid == inviter and invite.name == "小星")
            assert(not team.hasInvitationPending() and team.pullInvitation() == nil)
        )LUA");
        ASSERT_TRUE(pulled) << pulled.error().what();
        EXPECT_FALSE(team.has_invitation_pending());
    });

const GameTestRegistration TEAM_RPC_RETIREMENT(
    "TeamClientTest", "RetirementWithdrawsOnlyOwnRequestsAndIgnoresLateReplies",
    [](GameTest& fixture) {
        auto& root = fixture.root();
        auto context =
            ClientContext::create(root.logger(), Uuid(root.random()), Uuid(root.random()), 1, {});
        ASSERT_TRUE(context);
        auto rpc = std::static_pointer_cast<JsonRpc>((*context)->rpc_interface());
        TeamClient active(root, {}, *context);
        Json sent;
        {
            TeamClient retiring(root, {}, *context);
            ASSERT_TRUE(retiring.pull_full_update());
            auto requests = take_requests(**context);
            ASSERT_TRUE(requests);
            ASSERT_EQ(requests->size(), 1u);
            sent = std::move(requests->front());
            ASSERT_TRUE(retiring.accept_invitation(Uuid(root.random())));
            ASSERT_TRUE(active.pull_full_update());
        }
        auto remaining = take_requests(**context);
        ASSERT_TRUE(remaining);
        ASSERT_EQ(remaining->size(), 1u);
        EXPECT_EQ(remaining->front().get<String>("handler"), "team.fetchTeamStatus");
        ASSERT_TRUE(reply_to(*rpc, sent, JsonObject{{"invalid", true}}));
        ASSERT_TRUE(active.pull_full_update());
        ASSERT_FALSE(rpc->has_pending());
        ASSERT_TRUE(reply_to(*rpc, remaining->front(), JsonObject{{"teamUuid", Json{}}}));
        ASSERT_TRUE(active.update());
        EXPECT_FALSE(active.current_team());
    });

const GameTestRegistration TEAM_STATUS_SYNCHRONIZATION(
    "TeamClientTest", "AppearanceSyncRetainsDynamicStatusAndPendingForceAcrossReplies",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        // Drive each RPC explicitly; ordinary polling must not add unrelated requests.
        String intervalPatch = R"([
      {"op":"replace","path":"/invitationPollInterval","value":1000000000000},
      {"op":"replace","path":"/fullUpdateInterval","value":1000000000000},
      {"op":"replace","path":"/statusUpdateInterval","value":1000000000000}
    ])";
        auto intervalPath = File::relative_to(*directory, "assets/interface.config.patch");
        auto root = team_root(fixture, *directory, intervalPatch);
        ASSERT_TRUE(root);
        auto player = create_test_player(**root);
        ASSERT_TRUE(player) << player.error().what();
        auto uuid = (*player)->uuid();
        ASSERT_TRUE(uuid);
        auto name = (*player)->name();
        ASSERT_TRUE(name);
        Uuid peer((*root)->random());
        auto manager = TeamManager::create(**root);
        ASSERT_TRUE(manager);
        StringMap<List<Uuid>> connected;
        connected[*name] = {*uuid};
        connected["Team fixture peer"] = {peer};
        (*manager)->set_connected_players(std::move(connected));
        auto ownHandlers = (*manager)->authenticated_rpc_handlers(*uuid);
        auto peerHandlers = (*manager)->authenticated_rpc_handlers(peer);
        auto formTeam = [&]() -> std::expected<void, StarException> {
            auto invited = invoke_team(ownHandlers, "team.invite",
                                       JsonObject{{"inviteeName", "Team fixture peer"},
                                                  {"inviterUuid", uuid->hex()},
                                                  {"inviterName", *name}});
            if (!invited)
                return std::unexpected(std::move(invited.error()));
            auto polled = invoke_team(peerHandlers, "team.pollInvitation",
                                      JsonObject{{"playerUuid", peer.hex()}});
            if (!polled)
                return std::unexpected(std::move(polled.error()));
            auto accepted =
                invoke_team(peerHandlers, "team.acceptInvitation",
                            JsonObject{{"inviterUuid", uuid->hex()}, {"inviteeUuid", peer.hex()}});
            if (!accepted)
                return std::unexpected(std::move(accepted.error()));
            if (!accepted->is_null())
                return std::unexpected(StarException("Real team invitation was rejected", false));
            return {};
        };
        ASSERT_TRUE(formTeam());
        auto context =
            ClientContext::create((*root)->logger(), Uuid((*root)->random()), *uuid, 1, {});
        ASSERT_TRUE(context);
        // ClientContext owns this concrete RPC implementation; transport remains real.
        auto clientRpc = std::static_pointer_cast<JsonRpc>((*context)->rpc_interface());
        Logger logger;
        logger.remove_stdout_sink();
        JsonRpc server(logger);
        ASSERT_TRUE(server.register_handlers(ownHandlers));
        TeamClient team(**root, *player, *context);
        auto exchange = [&](ByteArray const& packet) -> std::expected<void, StarException> {
            if (auto received = server.receive(packet.span()); !received)
                return std::unexpected(std::move(received.error()));
            auto reply = server.send();
            if (!reply)
                return std::unexpected(std::move(reply.error()));
            if (auto received = clientRpc->receive(reply->span()); !received)
                return std::unexpected(std::move(received.error()));
            return team.update();
        };
        auto fetchTeam = [&]() -> std::expected<void, StarException> {
            if (auto pulled = team.pull_full_update(); !pulled)
                return std::unexpected(std::move(pulled.error()));
            auto packet = (*context)->write_update();
            if (!packet)
                return std::unexpected(std::move(packet.error()));
            return exchange(*packet);
        };
        auto submit = [&]() -> std::expected<ByteArray, StarException> {
            if (auto sent = team.status_update(); !sent)
                return std::unexpected(std::move(sent.error()));
            return (*context)->write_update();
        };
        auto checkPacket = [&](ByteArray const& packet, bool full, std::string_view phase) {
            SCOPED_TRACE(phase);
            DataStreamExternalBuffer stream(packet.span());
            List<Json> messages;
            ASSERT_TRUE(stream.read_container(messages));
            ASSERT_EQ(messages.size(), 1u);
            EXPECT_EQ(messages.front().get<String>("handler"), "team.updateStatus");
            auto args = messages.front().get("arguments");
            ASSERT_TRUE(args);
            EXPECT_EQ(args->contains("name"), full);
            EXPECT_EQ(args->contains("portrait"), full);
            for (auto key : {"health", "energy", "x", "y", "world", "warpMode"})
                EXPECT_EQ(args->contains(String(std::string_view(key))), true);
        };
        ASSERT_TRUE(fetchTeam());
        ASSERT_TRUE(team.current_team());
        auto firstTeam = team.current_team();
        auto initial = submit();
        ASSERT_TRUE(initial);
        checkPacket(*initial, true, "first membership");
        ASSERT_TRUE(exchange(*initial));
        ASSERT_TRUE(fetchTeam());
        auto initialPortrait = team.member_portrait(*uuid, {});
        ASSERT_TRUE(initialPortrait);
        ASSERT_TRUE(*initialPortrait);
        auto savedPortrait = (**initialPortrait).get("portrait");
        ASSERT_TRUE(savedPortrait);
        auto delta = submit();
        ASSERT_TRUE(delta);
        checkPacket(*delta, false, "ordinary dynamic update");
        ASSERT_TRUE(exchange(*delta));
        ASSERT_TRUE(fetchTeam());
        auto ownMember = std::find_if(team.members().begin(), team.members().end(),
                                      [&](auto const& member) { return member.uuid == *uuid; });
        ASSERT_NE(ownMember, team.members().end());
        EXPECT_EQ(ownMember->name, *name);
        auto retainedPortrait = team.member_portrait(*uuid, {});
        ASSERT_TRUE(retainedPortrait);
        ASSERT_TRUE(*retainedPortrait);
        auto actualPortrait = (**retainedPortrait).get("portrait");
        ASSERT_TRUE(actualPortrait);
        EXPECT_EQ(*actualPortrait, *savedPortrait);

        {
            auto lua = LuaRoot::create(**root);
            ASSERT_TRUE(lua);
            auto script = (*lua)->create_context(StringList{});
            auto callbacks = lua_bindings::make_player_callbacks(**root, **player);
            ASSERT_TRUE(script && callbacks && script->set_callbacks("player", *callbacks));
            auto publish = [&](bool full, String const& label, Json const& portrait) {
                auto packet = submit();
                ASSERT_TRUE(packet);
                checkPacket(*packet, full, "Lua team appearance");
                ASSERT_TRUE(exchange(*packet));
                auto roster = invoke_team(peerHandlers, "team.fetchTeamStatus",
                                          JsonObject{{"playerUuid", peer.hex()}});
                ASSERT_TRUE(roster);
                auto members = roster->get<JsonArray>("members");
                ASSERT_TRUE(members);
                auto subject = std::ranges::find_if(*members, [&](Json const& member) {
                    return member.get<String>("uuid") == uuid->hex();
                });
                ASSERT_NE(subject, members->end());
                EXPECT_EQ(subject->get<String>("name"), label);
                EXPECT_EQ(subject->get("portrait"), portrait);
                EXPECT_EQ((*player)->name(), *name);
                EXPECT_EQ((*player)->uuid(), *uuid);
            };

            auto alias = script->eval<String>(R"(
                assert(player.teamName() == nil and player.teamPortrait() == nil)
                local name = string.rep("星", 64)
                player.setTeamName(name)
                assert(player.teamName() == name)
                return name
            )");
            ASSERT_TRUE(alias) << alias.error().what();
            publish(true, *alias, *savedPortrait);

            auto layers = script->eval<Json>(R"(
                local portrait = {}
                for i = 1, 32 do
                  portrait[i] = {line = {{0, 0}, {2, 3}}, width = i}
                end
                player.setTeamPortrait(portrait)
                local seen = player.teamPortrait()
                assert(#seen == 32 and seen[1].width == 1 and seen[32].width == 32)
                return seen
            )");
            ASSERT_TRUE(layers) << layers.error().what();
            publish(true, *alias, *layers);

            auto unchanged = script->load(R"(
                local name, portrait = player.teamName(), player.teamPortrait()
                player.setTeamName(name)
                player.setTeamPortrait(portrait)
                player.setTeamName(name .. "x")
                assert(player.teamName() == name)
                assert(not pcall(player.setTeamName, false))
                portrait[33] = portrait[1]
                assert(not pcall(player.setTeamPortrait, portrait))
                assert(not pcall(player.setTeamPortrait, portrait[1]))
                assert(not pcall(player.setTeamPortrait, {portrait[1], {image = 9}}))
                assert(not pcall(player.setTeamPortrait, {{unrelated = true}}))
            )");
            ASSERT_TRUE(unchanged) << unchanged.error().what();
            EXPECT_EQ(script->eval<String>("return player.teamName()"), *alias);
            EXPECT_EQ(script->eval<Json>("return player.teamPortrait()"), *layers);
            publish(false, *alias, *layers);

            ASSERT_TRUE(script->load("player.setTeamName(''); assert(player.teamName() == nil)"));
            publish(true, *name, *layers);
            ASSERT_TRUE(script->load(R"(
                player.setTeamName("Alias")
                player.setTeamPortrait(jarray())
                assert(#player.teamPortrait() == 0)
            )"));
            publish(true, "Alias", JsonArray{});
            ASSERT_TRUE(script->load("player.setTeamName(nil); assert(player.teamName() == nil)"));
            publish(true, *name, JsonArray{});
            ASSERT_TRUE(script->load("player.setTeamPortrait(nil); "
                                     "assert(player.teamPortrait() == nil)"));
            publish(true, *name, *savedPortrait);
        }

        team.force_update();
        auto forced = submit();
        ASSERT_TRUE(forced);
        checkPacket(*forced, true, "explicit force");
        team.force_update();  // A late acknowledgment must not consume this new force.
        ASSERT_TRUE(exchange(*forced));
        auto stillForced = submit();
        ASSERT_TRUE(stillForced);
        checkPacket(*stillForced, true, "force while full reply is pending");
        ASSERT_TRUE(exchange(*stillForced));

        team.force_update();
        auto failed = submit();
        ASSERT_TRUE(failed);
        checkPacket(*failed, true, "full update to be rejected");
        DataStreamExternalBuffer requestStream(failed->span());
        List<Json> requests;
        ASSERT_TRUE(requestStream.read_container(requests));
        ASSERT_EQ(requests.size(), 1u);
        auto id = requests.front().get("id");
        ASSERT_TRUE(id);
        auto failure = DataStreamBuffer::serialize_container(
            List<Json>{JsonObject{{"command", "fail"}, {"id", *id}}});
        ASSERT_TRUE(failure);
        ASSERT_TRUE(clientRpc->receive(failure->span()));
        ASSERT_TRUE(team.update());
        auto retried = submit();
        ASSERT_TRUE(retried);
        checkPacket(*retried, false, "legacy remote failure releases the in-flight gate");
        ASSERT_TRUE(exchange(*retried));
        auto resumedDelta = submit();
        ASSERT_TRUE(resumedDelta);
        checkPacket(*resumedDelta, false, "dynamic update after recovery");
        ASSERT_TRUE(exchange(*resumedDelta));

        (*manager)->player_disconnected(*uuid);
        ASSERT_TRUE(formTeam());
        ASSERT_TRUE(fetchTeam());
        EXPECT_NE(team.current_team(), firstTeam);
        auto changedTeam = submit();
        ASSERT_TRUE(changedTeam);
        checkPacket(*changedTeam, true, "changed team");
        ASSERT_TRUE(exchange(*changedTeam));

        // A malformed second member must not publish the first or retire an unrelated RPC.
        auto before = team.member_status();
        ASSERT_EQ(before.size(), 2u);
        auto priorTeam = team.current_team();
        ASSERT_TRUE(team.pull_full_update());
        ASSERT_TRUE(team.invite_player("late peer"));
        auto pending = take_requests(**context);
        ASSERT_TRUE(pending);
        ASSERT_EQ(pending->size(), 2u);
        auto roster = invoke_team(ownHandlers, "team.fetchTeamStatus",
                                  JsonObject{{"playerUuid", uuid->hex()}});
        ASSERT_TRUE(roster);
        auto entries = roster->get<JsonArray>("members");
        ASSERT_TRUE(entries);
        ASSERT_EQ(entries->size(), 2u);
        entries->back() = JsonObject{};
        ASSERT_TRUE(reply_to(*clientRpc, pending->front(),
                             JsonObject{{"teamUuid", Uuid((*root)->random()).hex()},
                                        {"leader", peer.hex()},
                                        {"members", std::move(*entries)}}));
        EXPECT_FALSE(team.update());
        EXPECT_EQ(team.current_team(), priorTeam);
        EXPECT_EQ(team.member_status(), before);
        ASSERT_TRUE(reply_to(*clientRpc, pending->back(), Json("inviteeNotFound")));
        ASSERT_TRUE(team.update());
        auto results = team.pull_invite_results();
        ASSERT_EQ(results.size(), 1u);
        EXPECT_EQ(std::get<0>(results.front()), std::make_pair(String("late peer"), false));
        ASSERT_TRUE(fetchTeam());

        // The update owner, not wire arrival order, dispatches callbacks.
        ASSERT_TRUE(team.invite_player("first"));
        ASSERT_TRUE(team.invite_player("second"));
        auto invites = take_requests(**context);
        ASSERT_TRUE(invites);
        ASSERT_EQ(invites->size(), 2u);
        ASSERT_TRUE(reply_to(*clientRpc, invites->front(), Json("inviteeNotFound")));
        auto secondId = invites->back().get("id");
        ASSERT_TRUE(secondId);
        auto rejected = DataStreamBuffer::serialize_container(
            List<Json>{JsonObject{{"command", "fail"}, {"id", *secondId}}});
        ASSERT_TRUE(rejected);
        ASSERT_TRUE(clientRpc->receive(rejected->span()));
        EXPECT_TRUE(team.pull_invite_results().empty());
        ASSERT_TRUE(team.update());
        results = team.pull_invite_results();
        ASSERT_EQ(results.size(), 2u);
        EXPECT_EQ(std::get<0>(results.front()), std::make_pair(String("second"), true));
        EXPECT_EQ(std::get<0>(results.back()), std::make_pair(String("first"), false));

        ASSERT_TRUE(
            File::write_file(String(R"([{"op":"remove","path":"/invitationPollInterval"}])"),
                             intervalPath));
        ASSERT_TRUE((*root)->hot_reload());
        auto invalidInterval = team.update();
        ASSERT_FALSE(invalidInterval);
        EXPECT_TRUE(invalidInterval.error().is<AssetException>());
        EXPECT_EQ(invalidInterval.error().diagnostic_summary()->asset,
                  "/interface.config:invitationPollInterval");
        ASSERT_TRUE(File::write_file(intervalPatch, intervalPath));
        ASSERT_TRUE((*root)->hot_reload());
        ASSERT_TRUE(team.update());
    });

const GameTestRegistration TEAM_INVITATION_DISPLAY(
    "TeamManagerTest", "InvitationsDisplayOnlyTheConnectedCharactersPlainName",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = team_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto manager = server_team_manager(**root);
        ASSERT_TRUE(manager) << manager.error().what();
        TeamRpcPlayer sender(**manager, **root, "^green;星 Nova^reset;");
        TeamRpcPlayer recipient(**manager, **root, "Recipient");
        connect_team_players(**manager, {sender, recipient});
        sender.name = "Different name";
        send_team_invitation(sender, recipient);
        expect_team_reply(recipient.poll(), JsonObject{{"inviterUuid", sender.uuid.hex()},
                                                       {"inviterName", "星 Nova"}});
        expect_team_reply(recipient.accept(sender), {});
        EXPECT_TRUE((*manager)->get_team(sender.uuid));
        EXPECT_EQ((*manager)->get_team(sender.uuid), (*manager)->get_team(recipient.uuid));

        for (String const& name :
             {String("^red; \n"), String("^fo^red;nt=x;Name"), String(std::string(257, 'a'))}) {
            sender.name = name;
            connect_team_players(**manager, {sender, recipient});
            send_team_invitation(sender, recipient);
            expect_team_reply(recipient.poll(), JsonObject{{"inviterUuid", sender.uuid.hex()},
                                                           {"inviterName", sender.uuid.hex()}});
        }
    });

const GameTestRegistration TEAM_TRANSFER_AND_DISCONNECT(
    "TeamManagerTest", "FullTargetPreservesOldTeamAndTransferDisbandsOldPair",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = team_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto manager = server_team_manager(**root);
        ASSERT_TRUE(manager) << manager.error().what();
        auto& server = **manager;
        TeamRpcPlayer oldLeader(server, **root, "Ally");
        TeamRpcPlayer oldMate(server, **root, "Beck");
        TeamRpcPlayer targetLeader(server, **root, "Cam");
        TeamRpcPlayer targetMate(server, **root, "Drew");
        TeamRpcPlayer targetExtra(server, **root, "Ellis");
        connect_team_players(server, {oldLeader, oldMate, targetLeader, targetMate, targetExtra});
        join_team(oldLeader, oldMate);
        join_team(targetLeader, targetMate);
        join_team(targetLeader, targetExtra);
        auto oldTeam = server.get_team(oldLeader.uuid);
        auto targetTeam = server.get_team(targetLeader.uuid);
        ASSERT_TRUE(oldTeam);
        ASSERT_TRUE(targetTeam);
        ASSERT_NE(oldTeam, targetTeam);
        auto oldBefore = oldMate.fetch();
        auto targetBefore = targetLeader.fetch();
        ASSERT_TRUE(oldBefore) << oldBefore.error().what();
        ASSERT_TRUE(targetBefore) << targetBefore.error().what();

        send_team_invitation(targetLeader, oldLeader);
        receive_team_invitation(oldLeader, targetLeader);
        expect_team_reply(oldLeader.accept(targetLeader), "acceptInvitationFailed");
        expect_team_reply(oldLeader.accept(targetLeader), "noInvitationPending");
        EXPECT_EQ(server.get_team(oldLeader.uuid), oldTeam);
        EXPECT_EQ(server.get_team(oldMate.uuid), oldTeam);
        expect_team_reply(oldMate.fetch(), *oldBefore);
        expect_team_reply(targetLeader.fetch(), *targetBefore);

        server.player_disconnected(targetExtra.uuid);
        EXPECT_FALSE(server.get_team(targetExtra.uuid));
        EXPECT_EQ(server.get_pvp_team(targetExtra.uuid), 0);
        ASSERT_EQ(server.get_team(targetLeader.uuid), targetTeam);
        ASSERT_EQ(server.get_team(targetMate.uuid), targetTeam);
        join_team(targetLeader, oldLeader);
        EXPECT_EQ(server.get_team(oldLeader.uuid), targetTeam);
        EXPECT_EQ(server.get_team(targetLeader.uuid), targetTeam);
        EXPECT_EQ(server.get_team(targetMate.uuid), targetTeam);
        auto pvpTeam = server.get_pvp_team(targetLeader.uuid);
        EXPECT_NE(pvpTeam, 0);
        EXPECT_EQ(server.get_pvp_team(oldLeader.uuid), pvpTeam);
        EXPECT_FALSE(server.get_team(oldMate.uuid));
        EXPECT_EQ(server.get_pvp_team(oldMate.uuid), 0);
        expect_team_reply(oldMate.fetch(), JsonObject{{"version", TEAM_MANAGER_VERSION}});

        server.player_disconnected(oldLeader.uuid);
        EXPECT_FALSE(server.get_team(oldLeader.uuid));
        EXPECT_EQ(server.get_team(targetLeader.uuid), targetTeam);
        EXPECT_EQ(server.get_team(targetMate.uuid), targetTeam);
        server.player_disconnected(targetLeader.uuid);
        EXPECT_FALSE(server.get_team(targetLeader.uuid));
        EXPECT_FALSE(server.get_team(targetMate.uuid));
    });

const GameTestRegistration TEAM_STATUS_ATOMICITY(
    "TeamManagerTest", "LateStatusAndPortraitErrorsPreservePublishedSnapshot",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = team_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto manager = server_team_manager(**root);
        ASSERT_TRUE(manager) << manager.error().what();
        TeamRpcPlayer subject(**manager, **root, "Subject");
        TeamRpcPlayer peer(**manager, **root, "Peer");
        connect_team_players(**manager, {subject, peer});
        join_team(subject, peer);

        Json original = JsonObject{{"playerUuid", subject.uuid.hex()},
                                   {"name", "Original"},
                                   {"entity", 11},
                                   {"health", 0.75},
                                   {"energy", 0.5},
                                   {"x", 2.0},
                                   {"y", 3.0},
                                   {"warpMode", "BeamOnly"},
                                   {"world", "CustomWorld:original"},
                                   {"portrait", JsonArray{line_portrait(1.0)}},
                                   {"version", 1}};
        expect_team_reply(subject.call("team.updateStatus", original), {});
        auto before = subject.fetch();
        ASSERT_TRUE(before) << before.error().what();
        auto beforeMembers = before->get<JsonArray>("members");
        ASSERT_TRUE(beforeMembers);
        ASSERT_TRUE(std::ranges::any_of(*beforeMembers, [&](Json const& member) {
            return member.get<String>("uuid") == subject.uuid.hex() &&
                   member.get<String>("world") == "CustomWorld:original";
        }));

        Json updated = JsonObject{{"playerUuid", subject.uuid.hex()},
                                  {"name", "Updated"},
                                  {"entity", 22},
                                  {"health", 0.25},
                                  {"energy", 0.875},
                                  {"x", 4.0},
                                  {"y", 5.0},
                                  {"warpMode", "DeployOnly"},
                                  {"world", "CustomWorld:updated"},
                                  {"portrait", JsonArray{line_portrait(4.0)}},
                                  {"version", 0}};
        const std::pair<String, Json> invalid[] = {
            {"world", "not a world id"},
            {"portrait", JsonArray{line_portrait(4.0), JsonObject{{"image", 9}}}},
            {"version", "not an integer"},
        };
        for (auto const& [field, invalidValue] : invalid) {
            SCOPED_TRACE(field.utf8());
            auto malformed = updated.set(field, invalidValue);
            ASSERT_TRUE(malformed) << malformed.error().what();
            EXPECT_FALSE(subject.call("team.updateStatus", *malformed));
            expect_team_reply(subject.fetch(), *before);
        }

        expect_team_reply(subject.call("team.updateStatus", updated), {});
        auto after = subject.fetch();
        ASSERT_TRUE(after) << after.error().what();
        auto members = after->get<JsonArray>("members");
        ASSERT_TRUE(members);
        auto status = std::ranges::find_if(*members, [&](Json const& member) {
            return member.get<String>("uuid") == subject.uuid.hex();
        });
        ASSERT_NE(status, members->end());
        for (auto key : {"name", "entity", "health", "energy", "x", "y", "warpMode"}) {
            String field{std::string_view{key}};
            auto value = updated.get(field);
            ASSERT_TRUE(value);
            EXPECT_EQ(status->get(field), *value) << key;
        }
        EXPECT_EQ(status->get<String>("world"), "InstanceWorld:testarena");
        auto portrait = status->get<JsonArray>("portrait");
        ASSERT_TRUE(portrait);
        ASSERT_EQ(portrait->size(), 1u);
        EXPECT_EQ(portrait->front().get<float>("width"), 4.0f);
    });

const GameTestRegistration TEAM_AUTHENTICATED_REPLIES(
    "TeamManagerTest", "BoundIdentityOverridesRequestAndKeepsMethodSpecificReplies",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto root = team_root(fixture, *directory);
        ASSERT_TRUE(root) << root.error().what();
        auto manager = server_team_manager(**root);
        ASSERT_TRUE(manager) << manager.error().what();
        TeamRpcPlayer leader(**manager, **root, "Leader");
        TeamRpcPlayer member(**manager, **root, "Member");
        TeamRpcPlayer invitee(**manager, **root, "Invitee");
        connect_team_players(**manager, {leader, member, invitee});
        join_team(leader, member);
        auto teamId = (*manager)->get_team(leader.uuid);
        ASSERT_TRUE(teamId);
        auto before = leader.fetch();
        ASSERT_TRUE(before) << before.error().what();

        auto legacy = (*manager)->rpc_handlers();
        expect_team_reply(invoke_team(legacy, "team.fetchTeamStatus",
                                      JsonObject{{"playerUuid", leader.uuid.hex()}}),
                          *before);
        expect_team_reply(invitee.fetch(), JsonObject{{"version", TEAM_MANAGER_VERSION}});
        expect_team_reply(invitee.call("team.updateStatus",
                                       JsonObject{{"playerUuid", invitee.uuid.hex()}}),
                          "notAMemberOfTeam");
        expect_team_reply(member.call("team.fetchTeamStatus",
                                      JsonObject{{"playerUuid", leader.uuid.hex()},
                                                 {"_callerUuid", leader.uuid.hex()}}),
                          {});
        expect_team_reply(member.call("team.updateStatus",
                                      JsonObject{{"playerUuid", leader.uuid.hex()},
                                                 {"_callerUuid", leader.uuid.hex()},
                                                 {"name", "Spoofed"},
                                                 {"health", 0.5},
                                                 {"energy", 0.5},
                                                 {"x", 0.0},
                                                 {"y", 0.0},
                                                 {"warpMode", "None"}}),
                          "unauthorized");
        expect_team_reply(member.call("team.invite", JsonObject{{"inviterUuid", leader.uuid.hex()},
                                                                {"_callerUuid", leader.uuid.hex()},
                                                                {"inviterName", leader.name},
                                                                {"inviteeName", invitee.name}}),
                          "unauthorized");
        expect_team_reply(invitee.poll(), {});
        expect_team_reply(member.call("team.makeLeader",
                                      JsonObject{{"playerUuid", member.uuid.hex()},
                                                 {"_callerUuid", leader.uuid.hex()},
                                                 {"teamUuid", teamId->hex()}}),
                          "unauthorized");
        expect_team_reply(member.call("team.removeFromTeam",
                                      JsonObject{{"playerUuid", leader.uuid.hex()},
                                                 {"_callerUuid", leader.uuid.hex()},
                                                 {"teamUuid", teamId->hex()}}),
                          "unauthorized");
        expect_team_reply(leader.fetch(), *before);

        send_team_invitation(leader, invitee);
        expect_team_reply(member.call("team.pollInvitation",
                                      JsonObject{{"playerUuid", invitee.uuid.hex()},
                                                 {"_callerUuid", invitee.uuid.hex()}}),
                          {});
        receive_team_invitation(invitee, leader);
        expect_team_reply(member.call("team.acceptInvitation",
                                      JsonObject{{"inviterUuid", leader.uuid.hex()},
                                                 {"inviteeUuid", invitee.uuid.hex()},
                                                 {"_callerUuid", invitee.uuid.hex()}}),
                          "unauthorized");
        expect_team_reply(invitee.accept(leader), {});
        EXPECT_EQ((*manager)->get_team(invitee.uuid), teamId);
    });

const GameTestRegistration
    TEAM_INVITATION_LIFETIME("TeamManagerTest",
                             "PollConsumesQueuedInvitationAndReplacementOrExpiryInvalidatesAccept",
                             [](GameTest& fixture) {
                                 TestDirectory directory(fixture.root().random());
                                 ASSERT_TRUE(directory);
                                 auto root = team_root(fixture, *directory);
                                 ASSERT_TRUE(root) << root.error().what();
                                 auto manager = server_team_manager(**root);
                                 ASSERT_TRUE(manager) << manager.error().what();
                                 TeamRpcPlayer first(**manager, **root, "First");
                                 TeamRpcPlayer second(**manager, **root, "Second");
                                 TeamRpcPlayer recipient(**manager, **root, "Recipient");
                                 connect_team_players(**manager, {first, second, recipient});

                                 send_team_invitation(first, recipient);
                                 expect_team_reply(recipient.accept(first), "noInvitationPending");
                                 receive_team_invitation(recipient, first);
                                 expect_team_reply(recipient.poll(), {});
                                 send_team_invitation(second, recipient);
                                 expect_team_reply(recipient.accept(first), "noInvitationPending");
                                 receive_team_invitation(recipient, second);
                                 expect_team_reply(recipient.poll(), {});
                                 expect_team_reply(recipient.accept(first), "noInvitationPending");
                                 expect_team_reply(recipient.accept(second), {});
                                 expect_team_reply(recipient.accept(second), "noInvitationPending");

                                 send_team_invitation(first, recipient);
                                 send_team_invitation(first, second);
                                 receive_team_invitation(second, first);
                                 (*manager)->player_disconnected(first.uuid);
                                 expect_team_reply(recipient.poll(), {});
                                 expect_team_reply(second.accept(first), "noInvitationPending");

                                 // A zero timeout expires an already-polled invitation without a sleep or test clock.
                                 auto expiring = server_team_manager(**root, 0.0);
                                 ASSERT_TRUE(expiring) << expiring.error().what();
                                 TeamRpcPlayer sender(**expiring, **root, "Sender");
                                 TeamRpcPlayer receiver(**expiring, **root, "Receiver");
                                 connect_team_players(**expiring, {sender, receiver});
                                 send_team_invitation(sender, receiver);
                                 receive_team_invitation(receiver, sender);
                                 expect_team_reply(receiver.accept(sender), "noInvitationPending");
                                 EXPECT_FALSE((*expiring)->get_team(receiver.uuid));
                                 EXPECT_FALSE((*expiring)->get_team(sender.uuid));
                             });
}  // namespace
