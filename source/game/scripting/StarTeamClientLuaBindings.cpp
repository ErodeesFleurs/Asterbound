module;
import std;
import star.format;
import star.string;
import star.json;

// Match client include order for SIMD intrinsics used by xxhash.
import star.data_stream;
import star.lua;
import star.uuid;

module star.team_client_lua_bindings;
import star.team_client;

namespace Star {

std::expected<LuaCallbacks, StarException>
lua_bindings::make_team_client_callbacks(TeamClient& team) {
    LuaCallbacks callbacks;
    auto result =
        callbacks
            .register_all(bind_method<&TeamClient::is_member_of_team>("isMemberOfTeam", team),
                          bind_method<&TeamClient::invite_player>("invitePlayer", team),
                          bind_callback("acceptInvitation",
                                        [&team](String const& inviter) {
                                            return Uuid::from_hex(inviter.utf8())
                                                .and_then([&team](Uuid const& uuid) {
                                                    return team.accept_invitation(uuid);
                                                });
                                        }),
                          bind_method<&TeamClient::has_invitation_pending>("hasInvitationPending",
                                                                           team),
                          bind_callback("pullInvitation",
                                        [&team]() -> std::optional<Json> {
                                            if (!team.has_invitation_pending())
                                                return {};
                                            auto [uuid, name] = team.pull_invitation();
                                            return JsonObject{{"uuid", uuid.hex()},
                                                              {"name", std::move(name)}};
                                        }),
                          bind_method<&TeamClient::member_status>("members", team),
                          bind_callback("memberPortrait",
                                        [&team](String const& player,
                                                std::optional<std::uint64_t> knownRevision) {
                                            return Uuid::from_hex(player.utf8())
                                                .and_then([&](Uuid const& uuid) {
                                                    return team.member_portrait(uuid,
                                                                                knownRevision);
                                                });
                                        }),
                          bind_callback("isTeamLeader",
                                        [&team](std::optional<String> const& player)
                                            -> std::expected<bool, StarException> {
                                            if (!player)
                                                return team.is_team_leader();
                                            return Uuid::from_hex(player->utf8())
                                                .transform([&team](Uuid const& uuid) {
                                                    return team.is_team_leader(uuid);
                                                });
                                        }),
                          bind_callback("currentTeam",
                                        [&team] {
                                            return team.current_team().transform(
                                                [](Uuid const& uuid) { return uuid.hex(); });
                                        }),
                          bind_callback("makeLeader",
                                        [&team](String const& player) {
                                            return Uuid::from_hex(player.utf8())
                                                .and_then([&team](Uuid const& uuid) {
                                                    return team.make_leader(uuid);
                                                });
                                        }),
                          bind_callback("removeFromTeam", [&team](String const& player) {
                              return Uuid::from_hex(player.utf8())
                                  .and_then([&team](Uuid const& uuid) {
                                      return team.remove_from_team(uuid);
                                  });
                          }));
    if (!result)
        return std::unexpected(std::move(result.error()));
    return callbacks;
}

}  // namespace Star
