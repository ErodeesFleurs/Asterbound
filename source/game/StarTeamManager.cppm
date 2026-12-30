module;
import star.format;
import star.json;

import star.string;
import star.data_stream;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.drawable;
import star.uuid;
import star.json_rpc;
import star.strong_typedef;
import star.vector;
import star.celestial_coordinate;
import star.game_types;
import star.warping;
import star.damage_types;
import std;
import star.map;
import star.ordered_map;
import star.version;

namespace Star {

extern VersionNumber const TEAM_MANAGER_VERSION;
class Root;

String team_invitation_name(String const& name, Uuid const& inviter);

class TeamManager {
public:
    struct TeamMembership {
        Uuid teamUuid;
        TeamNumber pvpTeamNumber;
    };

    [[nodiscard]] static std::expected<std::shared_ptr<TeamManager>, StarException>
    create(Root& root);

    JsonRpcHandlers rpc_handlers();

    JsonRpcHandlers authenticated_rpc_handlers(Uuid const& callerUuid);

    void set_connected_players(StringMap<List<Uuid>> connectedPlayers);
    void player_disconnected(Uuid const& playerUuid);

    TeamNumber get_pvp_team(Uuid const& playerUuid);
    HashMap<Uuid, TeamMembership> get_team_memberships() const;
    std::optional<Uuid> get_team(Uuid const& playerUuid) const;
private:
    TeamManager(Root& root, unsigned maxTeamSize, double invitationTimeout, bool secureTeams);
    struct TeamMember {
        String name;
        int entity;
        float healthPercentage;
        float energyPercentage;
        WorldId world;
        Vec2F position;
        WarpMode warpMode;

        int version = 0;

        Json portrait;  // Canonical drawable JSON; null represents an empty portrait.
    };

    struct Team {
        explicit Team(Uuid const& leader) : leaderUuid(leader) {}

        Uuid leaderUuid;
        TeamNumber pvpTeamNumber = 0;

        Map<Uuid, TeamMember> members;
    };

    using InvitationTime =
        std::chrono::time_point<std::chrono::steady_clock, std::chrono::duration<double>>;

    struct PolledInvitation {
        PolledInvitation(Uuid const& inviter, InvitationTime time)
            : inviterUuid(inviter),
              polledAt(time) {}

        Uuid inviterUuid;
        InvitationTime polledAt;
    };

    void purge_invitations_for_(Uuid const& playerUuid);
    void purge_invitations_from_(Uuid const& playerUuid);
    void expire_polled_invitations_();

    std::optional<std::reference_wrapper<String const>>
    connected_player_name_(Uuid const& playerUuid) const;

    Uuid create_team_(Uuid const& leaderUuid);
    bool add_to_team_(Uuid const& playerUuid, Uuid const& teamUuid);
    bool remove_from_team_(Uuid const& playerUuid, Uuid const& teamUuid);

    Root& root_;
    mutable std::recursive_mutex mutex_;
    Map<Uuid, Team> teams_;
    StringMap<List<Uuid>> connectedPlayers_;
    Map<Uuid, Uuid> invitations_;  // Invitee to inviter; never retain a supplied display name.
    // New grants append in polling order; a new invite revokes the old grant for that player.
    OrderedHashMap<Uuid, PolledInvitation> polledInvitations_;

    unsigned maxTeamSize_;
    std::chrono::duration<double> polledInvitationTimeout_;
    bool secureTeams_;

    TeamNumber pvpTeamCounter_;

    JsonRpcHandlers rpc_handlers_(std::optional<Uuid> const& trustedCaller);

    [[nodiscard]] std::expected<Json, StarException>
    fetch_team_status_(Json const& args, std::optional<Uuid> const& trustedCaller);
    [[nodiscard]] std::expected<Json, StarException>
    update_status_(Json const& args, std::optional<Uuid> const& trustedCaller);
    [[nodiscard]] std::expected<Json, StarException>
    invite_(Json const& args, std::optional<Uuid> const& trustedCaller);
    [[nodiscard]] std::expected<Json, StarException>
    poll_invitation_(Json const& args, std::optional<Uuid> const& trustedCaller);
    [[nodiscard]] std::expected<Json, StarException>
    accept_invitation_(Json const& args, std::optional<Uuid> const& trustedCaller);
    [[nodiscard]] std::expected<Json, StarException>
    remove_from_team_(Json const& args, std::optional<Uuid> const& trustedCaller);
    [[nodiscard]] std::expected<Json, StarException>
    make_leader_(Json const& args, std::optional<Uuid> const& trustedCaller);
};

}  // namespace Star

export module star.team_manager;

export namespace Star {
using ::Star::TEAM_MANAGER_VERSION;
using ::Star::TeamManager;
using ::Star::team_invitation_name;
}  // namespace Star
