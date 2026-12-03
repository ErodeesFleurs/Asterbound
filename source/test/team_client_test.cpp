#include "gtest/gtest.h"

import std;
import star.algorithm;
import star.assets;
import star.byte_array;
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
import star.map;
import star.player;
import star.player_factory;
import star.root;
import star.string;
import star.team_client;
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
    auto packet = DataStreamBuffer::serialize_container(List<Json>{
        JsonObject{{"command", "response"}, {"id", std::move(*id)}, {"result", std::move(result)}}});
    if (!packet)
        return std::unexpected(std::move(packet.error()));
    return rpc.receive(packet->span());
}

std::expected<std::unique_ptr<Root>, StarException>
team_root(GameTest& fixture, String const& directory, String const& intervalPatch) {
    auto overlay = File::relative_to(directory, "assets");
    if (auto made = File::create_directories(overlay); !made)
        return std::unexpected(std::move(made.error()));
    auto path = File::relative_to(overlay, "interface.config.patch");
    if (auto written = File::write_file(intervalPatch, path); !written)
        return std::unexpected(std::move(written.error()));
    auto settings = fixture.root_settings();
    settings.assetSources.push_back(overlay);
    settings.storageDirectory = File::relative_to(directory, "storage");
    settings.runtimeConfigFile = {};
    settings.logDirectory = {};
    settings.logFile = {};
    settings.includeUGC = false;
    return Root::create(std::move(settings));
}

const GameTestRegistration TEAM_POLL_CADENCE(
    "TeamClientTest", "SoloRepliesAndDelayedInvitationsRespectPollingGates",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        // Expired from the initial zero timestamp, but not during these immediate exchanges.
        auto elapsed = std::chrono::steady_clock::now().time_since_epoch();
        auto interval = std::chrono::duration<double>(elapsed).count() / 2;
        auto patch = Star::format(R"([
          {{"op":"replace","path":"/invitationPollInterval","value":{0}}},
          {{"op":"replace","path":"/fullUpdateInterval","value":{0}}}
        ])", interval);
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
                auto method = request.get_string("handler");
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
                if (request.get_string("handler") == "team.pollInvitation")
                    delayed.push_back(request);
            }
        }
        ASSERT_EQ(delayed.size(), 1u);
        Uuid inviter((*root)->random());
        ASSERT_TRUE(reply_to(*rpc, delayed.front(),
                             JsonObject{{"inviterUuid", inviter.hex()}, {"inviterName", "peer"}}));
        ASSERT_TRUE(team.update());
        ASSERT_TRUE(team.has_invitation_pending());
        EXPECT_EQ(team.pull_invitation().first, inviter);
        team.force_update();
        ASSERT_TRUE(team.update());
        auto next = take_requests(**context);
        ASSERT_TRUE(next);
        ASSERT_EQ(next->size(), 1u);
        EXPECT_EQ(next->front().get_string("handler"), "team.pollInvitation");
    });

const GameTestRegistration TEAM_STATUS_SYNCHRONIZATION(
    "TeamClientTest", "AppearanceSyncRetainsDynamicStatusAndPendingForceAcrossReplies",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        // Drive each RPC explicitly; ordinary polling must not add unrelated requests.
        String intervalPatch = R"([
      {"op":"replace","path":"/invitationPollInterval","value":1000000000000},
      {"op":"replace","path":"/fullUpdateInterval","value":1000000000000},
      {"op":"replace","path":"/statusUpdateInterval","value":1000000000000}
    ])";
        auto intervalPath = File::relative_to(*directory, "assets/interface.config.patch");
        auto root = team_root(fixture, *directory, intervalPatch);
        ASSERT_TRUE(root);
        auto factory = (*root)->player_factory();
        ASSERT_TRUE(factory);
        auto player = (*factory)->create();
        ASSERT_TRUE(player);
        ASSERT_TRUE((*player)->finalize_creation());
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
            EXPECT_EQ(messages.front().get_string("handler"), "team.updateStatus");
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
        auto entries = roster->get_array("members");
        ASSERT_TRUE(entries);
        ASSERT_EQ(entries->size(), 2u);
        entries->back() = JsonObject{};
        ASSERT_TRUE(reply_to(*clientRpc, pending->front(),
                             JsonObject{{"teamUuid", Uuid((*root)->random()).hex()},
                                        {"leader", peer.hex()}, {"members", std::move(*entries)}}));
        EXPECT_FALSE(team.update());
        EXPECT_EQ(team.current_team(), priorTeam);
        EXPECT_EQ(team.member_status(), before);
        ASSERT_TRUE(reply_to(*clientRpc, pending->back(), Json("inviteeNotFound")));
        ASSERT_TRUE(team.update());
        auto results = team.pull_invite_results();
        ASSERT_EQ(results.size(), 1u);
        EXPECT_EQ(std::get<0>(results.front()), std::make_pair(String("late peer"), false));
        ASSERT_TRUE(fetchTeam());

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
}  // namespace
