module;
import star.format;
import star.json;

import star.data_stream;
import star.uuid;
import star.string;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.drawable;
import star.strong_typedef;
import star.vector;
import star.celestial_coordinate;
import star.task;
import star.game_types;
import star.warping;
import star.json_rpc;
import std;
import star.version;

namespace Star {

extern VersionNumber const TEAM_CLIENT_VERSION;

class Root;
class Player;
class ClientContext;

class TeamClient {
public:
    struct Member {
        String name;
        Uuid uuid;
        int entity;
        float healthPercentage;
        float energyPercentage;
        WorldId world;
        Vec2F position;
        WarpMode warpMode;
        List<Drawable> portrait;
        std::uint64_t portraitRevision = 0;
    };

    TeamClient(Root& root, std::shared_ptr<Player> mainPlayer,
               std::shared_ptr<ClientContext> clientContext);
    TeamClient(TeamClient const&) = delete;
    TeamClient& operator=(TeamClient const&) = delete;
    ~TeamClient();

    [[nodiscard]] std::expected<void, StarException> invite_player(String const& playerName);
    [[nodiscard]] std::expected<void, StarException> accept_invitation(Uuid const& inviterUuid);

    std::optional<Uuid> current_team() const;

    [[nodiscard]] std::expected<void, StarException> make_leader(Uuid const& playerUuid);
    [[nodiscard]] std::expected<void, StarException> remove_from_team(Uuid const& playerUuid);

    bool is_team_leader();
    bool is_team_leader(Uuid const& playerUuid);
    bool is_member_of_team();

    bool has_invitation_pending();
    std::pair<Uuid, String> pull_invitation();
    List<std::variant<std::pair<String, bool>, StringList>> pull_invite_results();

    [[nodiscard]] std::expected<void, StarException> update();

    [[nodiscard]] std::expected<void, StarException> pull_full_update();
    [[nodiscard]] std::expected<void, StarException> status_update();

    void force_update();
    void set_main_player(std::shared_ptr<Player> player);

    List<Member> const& members() const;
    JsonArray member_status() const;
    [[nodiscard]] std::expected<std::optional<Json>, StarException>
    member_portrait(Uuid const& uuid, std::optional<std::uint64_t> knownRevision) const;
private:
    enum class RpcPoll { None, Invitation, FullUpdate, StatusUpdate };

    using RpcResponseFunction = std::function<std::expected<void, StarException>(Json const&)>;
    struct RpcResponseHandler {
        TaskFuture<Json> reply;
        RpcResponseFunction callback;
        RpcPoll poll;
    };

    [[nodiscard]] std::expected<void, StarException>
    invoke_remote_(String const& method, Json args, RpcResponseFunction responseFunction = {},
                   RpcPoll poll = RpcPoll::None);
    [[nodiscard]] std::expected<void, StarException> handle_rpc_responses_();
    void set_rpc_poll_running_(RpcPoll poll, bool running);

    [[nodiscard]] std::expected<void, StarException>
    write_player_data_(JsonObject& request, std::shared_ptr<Player> player,
                       bool fullWrite = false) const;

    [[nodiscard]] std::expected<void, StarException> apply_full_update_(Json const& response);
    void clear_team_();

    Root& root_;
    std::shared_ptr<Player> mainPlayer_;
    std::shared_ptr<ClientContext> clientContext_;
    std::optional<Uuid> teamUuid_;

    Uuid teamLeader_;

    List<Member> members_;
    std::uint64_t nextPortraitRevision_ = 0;

    bool hasPendingInvitation_;
    bool invitationPollRunning_ = false;
    std::pair<Uuid, String> pendingInvitation_;
    std::chrono::time_point<std::chrono::steady_clock, std::chrono::duration<double>>
        pollInvitationsTimer_;
    List<std::variant<std::pair<String, bool>, StringList>> pendingInviteResults_;

    bool fullUpdateRunning_;
    std::chrono::time_point<std::chrono::steady_clock, std::chrono::duration<double>>
        fullUpdateTimer_;

    bool statusUpdateRunning_;
    std::chrono::time_point<std::chrono::steady_clock, std::chrono::duration<double>>
        statusUpdateTimer_;
    std::optional<std::chrono::time_point<std::chrono::steady_clock, std::chrono::duration<double>>>
        lastFullStatusUpdate_;
    bool fullStatusRequired_ = true;
    std::uint64_t sentAppearanceRevision_ = 0;

    std::stop_source rpcLifetime_;
    std::deque<RpcResponseHandler> pendingResponses_;
    bool dispatchForward_ = false;

    int teamManagerVersion_ = 0;
};

}  // namespace Star

export module star.team_client;

export namespace Star {
using ::Star::TEAM_CLIENT_VERSION;
using ::Star::Player;
using ::Star::ClientContext;
using ::Star::TeamClient;
}  // namespace Star
