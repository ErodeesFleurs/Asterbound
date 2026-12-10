module;
#ifdef STAR_ENABLE_STEAM_INTEGRATION
#include "steam/steam_api.h"
#include "steam/steam_api_flat.h"
#endif
#ifdef STAR_ENABLE_DISCORD_INTEGRATION
#include "discord/discord.h"
#endif
import std;
import star.format;
import star.byte_array;

import star.string;
import star.list;
import star.map;
import star.input_event;
import star.application;
import star.host_address;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;

#ifdef STAR_ENABLE_STEAM_INTEGRATION
import star.steam_dispatch;
#endif

import star.platform_services_pc;
import star.algorithm;
import star.strong_typedef;
import star.rpc_promise;

namespace Star {

class PcP2PNetworkingService : public P2PNetworkingService {
public:
    PcP2PNetworkingService(std::shared_ptr<PcPlatformServicesState> state);
    ~PcP2PNetworkingService() override;

    [[nodiscard]] std::expected<void, StarException> set_join_unavailable() override;
    [[nodiscard]] std::expected<void, StarException>
    set_join_local(std::uint32_t capacity) override;
    [[nodiscard]] std::expected<void, StarException>
    set_join_remote(HostAddressWithPort location) override;
    [[nodiscard]] std::expected<void, StarException>
    set_activity_data(std::string_view title, std::string_view details, std::int64_t startTime,
                      std::optional<std::pair<std::uint16_t, std::uint16_t>>) override;

    std::variant<std::monostate, P2PNetworkingPeerId, HostAddressWithPort>
    pull_pending_join() override;
    std::optional<std::pair<String, RpcPromiseKeeper<P2PJoinRequestReply>>>
    pull_join_request() override;

    void set_accepting_p2_p_connections(bool acceptingP2PConnections) override;
    List<std::unique_ptr<P2PSocket>> accept_p2_p_connections() override;
    [[nodiscard]] std::expected<void, StarException> update() override;
    [[nodiscard]] std::expected<std::unique_ptr<P2PSocket>, StarException>
    connect_to_peer(P2PNetworkingPeerId peerId) override;

    [[nodiscard]] std::expected<void, StarException>
    add_pending_join(std::string_view connectionString);
private:
    struct JoinUnavailable {
        auto operator<=>(JoinUnavailable const&) const = default;
    };
    struct JoinLocal {
        bool operator==(JoinLocal const& rhs) const {
            return capacity == rhs.capacity;
        };
        std::uint32_t capacity;
    };
    using JoinLocation = std::variant<JoinUnavailable, JoinLocal, HostAddressWithPort>;

    struct DiscordPeer {
        std::int64_t user;
        std::int64_t lobby;
        std::string_view secret;
    };
    using PeerTarget = std::variant<std::uint64_t, DiscordPeer>;
    // Borrows the null-terminated invitation; caller holds m_mutex.
    std::expected<PeerTarget, StarException> parse_peer_(std::string_view target) const;
    std::expected<void, StarException> queue_invitation_(std::string_view command);

#ifdef STAR_ENABLE_STEAM_INTEGRATION

    struct SteamP2PSocket : P2PSocket {
        explicit SteamP2PSocket(PcP2PNetworkingService& service) : parent(service) {}
        ~SteamP2PSocket();

        bool is_open() override;
        [[nodiscard]] std::expected<bool, StarException>
        send_message(ByteArray const& message) override;
        [[nodiscard]] std::expected<std::optional<ByteArray>, StarException>
        receive_message() override;

        std::mutex mutex;
        std::optional<StarException> error;
        std::reference_wrapper<PcP2PNetworkingService> parent;
        CSteamID steamId = CSteamID();
        Deque<ByteArray> incoming;
        bool connected = false;
    };

    enum class SteamSession { Outgoing, Accepted };
    std::unique_ptr<SteamP2PSocket> create_steam_p2_p_socket_(CSteamID steamId, SteamSession session);

    std::expected<void, StarException>
    steam_on_connection_failure_(P2PSessionConnectFail_t& callback);
    std::expected<void, StarException>
    steam_on_join_requested_(GameRichPresenceJoinRequested_t& callback);
    std::expected<void, StarException> steam_on_session_request_(P2PSessionRequest_t& callback);

    void steam_close_socket_(SteamP2PSocket& socket);
    std::expected<void, StarException> steam_receive_all_();

#endif

#ifdef STAR_ENABLE_DISCORD_INTEGRATION

    // Core dispatch, token access and service teardown are serialized by
    // PcPlatformServicesState::discordMutex (always before m_mutex).
    // SDK callbacks retain only this token, never the service or its Core owner.
    struct DiscordCallbackLifetime {
        std::optional<std::reference_wrapper<PcP2PNetworkingService>> service;
    };

    enum class DiscordSocketMode { Startup, Connected, Disconnected };

    struct DiscordP2PSocket : P2PSocket {
        DiscordP2PSocket() = default;
        ~DiscordP2PSocket() override;

        bool is_open() override;
        [[nodiscard]] std::expected<bool, StarException>
        send_message(ByteArray const& message) override;
        [[nodiscard]] std::expected<std::optional<ByteArray>, StarException>
        receive_message() override;

        std::mutex mutex;
        std::optional<StarException> error;
        std::shared_ptr<PcPlatformServicesState> state;
        std::shared_ptr<DiscordCallbackLifetime> lifetime;
        std::uint64_t connectionGeneration = 0;
        DiscordSocketMode mode = DiscordSocketMode::Disconnected;
        discord::LobbyId lobbyId = {};
        discord::UserId remoteUserId;
        Deque<ByteArray> incoming;
    };

    std::expected<std::unique_ptr<P2PSocket>, StarException>
    discord_connect_remote_(DiscordPeer const& peer);
    void discord_close_socket_(DiscordP2PSocket& socket);
    void discord_release_lobby_();
    void discord_disconnect_callbacks_();

    void discord_on_receive_message_(discord::LobbyId lobbyId, discord::UserId userId,
                                     discord::NetworkChannelId channel,
                                     std::span<std::uint8_t const> data);
    void discord_on_lobby_member_connect_(discord::LobbyId lobbyId, discord::UserId userId);
    void discord_on_lobby_member_update_(discord::LobbyId lobbyId, discord::UserId userId);
    void discord_on_lobby_member_disconnect_(discord::LobbyId lobbyId, discord::UserId userId);

#endif

    std::expected<void, StarException> set_join_location_(JoinLocation joinLocation);

    std::shared_ptr<PcPlatformServicesState> state_;
#ifdef STAR_ENABLE_STEAM_INTEGRATION
    SteamCallback<PcP2PNetworkingService, P2PSessionConnectFail_t> callbackConnectionFailure_;
    SteamCallback<PcP2PNetworkingService, GameRichPresenceJoinRequested_t> callbackJoinRequested_;
    SteamCallback<PcP2PNetworkingService, P2PSessionRequest_t> callbackSessionRequest_;
#endif

    std::mutex mutex_;
    JoinLocation joinLocation_;
    bool acceptingP2PConnections_ = false;
    List<std::unique_ptr<P2PSocket>> pendingIncomingConnections_;
    std::variant<std::monostate, P2PNetworkingPeerId, HostAddressWithPort> pendingJoin_;

#ifdef STAR_ENABLE_STEAM_INTEGRATION

    HashMap<uint64, std::reference_wrapper<SteamP2PSocket>> steamOpenSockets_;
    std::string steamStatusText_;
    std::optional<std::pair<std::uint16_t, std::uint16_t>> steamStatusPlayers_;
    std::chrono::steady_clock::time_point steamStatusRetryAfter_{};

#endif

#ifdef STAR_ENABLE_DISCORD_INTEGRATION

    std::shared_ptr<DiscordCallbackLifetime> discordLifetime_ =
        std::make_shared<DiscordCallbackLifetime>();
    std::uint64_t discordLobbyGeneration_ = 0;
    bool discordLobbiesAvailable_ = true;
    bool discordHostDeferred_ = false;
    std::uint64_t discordConnectionGeneration_ = 0;

    List<std::pair<discord::UserId, String>> discordJoinRequests_;
    List<std::pair<discord::UserId, RpcPromise<P2PJoinRequestReply>>> pendingDiscordJoinRequests_;

    HashMap<discord::UserId, std::reference_wrapper<DiscordP2PSocket>> discordOpenSockets_;
    String discordActivityTitle_;
    String discordActivityDetails_;
    std::int64_t discordActivityStartTime_ = 0;
    std::optional<std::pair<std::uint16_t, std::uint16_t>> discordPartySize_;
    std::optional<discord::UserId> discordActivityJoinUser_;
    bool discordForceUpdateActivity_ = false;
    bool discordUpdatingActivity_ = false;
    struct DiscordLobby {
        discord::LobbyId id;
        String secret;  // Empty for remote memberships.
        discord::UserId owner;
    };
    std::optional<DiscordLobby> discordServerLobby_;

    int discordOnActivityJoinToken_ = -1;
    int discordOnActivityRequestToken_ = -1;
    int discordOnReceiveMessage_ = -1;
    int discordOnLobbyMemberConnect_ = -1;
    int discordOnLobbyMemberUpdate_ = -1;
    int discordOnLobbyMemberDisconnect_ = -1;

#endif
};

}  // namespace Star

export module star.p2p_networking_service_pc;

export namespace Star {
using ::Star::PcP2PNetworkingService;
}
