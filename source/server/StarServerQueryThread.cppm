module;

import std;
import star.data_stream_devices;
import star.format;
import star.host_address;
import star.map;
import star.string;
import star.thread;
import star.udp;
import star.universe_server;

export module star.server_query;

export namespace Star {

namespace server_query {
using Timestamp = std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>;
using Player = std::pair<String, Timestamp>;
inline constexpr std::uint8_t MAX_PLAYERS = std::numeric_limits<std::uint8_t>::max();

constexpr std::uint8_t player_count(std::uint64_t count) {
    return static_cast<std::uint8_t>(std::min<std::uint64_t>(count, MAX_PLAYERS));
}

[[nodiscard]] std::expected<void, StarException>
write_players(DataStreamBuffer& response, std::span<Player const> players, Timestamp now);
}  // namespace server_query

class ServerQueryThread : public Thread {
public:
    [[nodiscard]] static std::expected<std::unique_ptr<ServerQueryThread>, StarException>
    create(UniverseServer& universe, HostAddressWithPort const& bindAddress);
    ~ServerQueryThread() override;

    [[nodiscard]] std::expected<void, StarException> start();
    void stop();
protected:
    [[nodiscard]] std::expected<void, StarException> run() override;
private:
    ServerQueryThread(UniverseServer& universe, std::unique_ptr<UdpServer> server,
                      std::uint8_t maxPlayers, String serverName);
    static constexpr std::uint8_t A2S_CHALLENGE_REQUEST = 0x57;
    static constexpr std::uint8_t A2S_CHALLENGE_RESPONSE = 0x41;
    static constexpr std::uint8_t A2S_INFO_REQUEST = 0x54;
    static constexpr std::uint8_t A2S_INFO_REPLY = 0x49;
    static constexpr std::uint8_t A2S_PLAYER_REQUEST = 0x55;
    static constexpr std::uint8_t A2S_RULES_REQUEST = 0x56;
    static constexpr std::uint8_t A2S_RULES_REPLY = 0x45;
    static constexpr std::uint8_t A2S_VERSION = 0x07;
    static constexpr std::uint8_t A2S_ENV_WINDOWS = 'w';
    static constexpr std::uint8_t A2S_ENV_LINUX = 'l';
    static constexpr std::uint8_t A2S_ENV_MAC = 'm';
    static constexpr std::uint8_t A2S_TYPE_DEDICATED = 'd';
    static constexpr std::uint8_t A2S_VAC_OFF = 0x00;
    static constexpr std::string_view A2S_INFO_REQUEST_STRING = "Source Engine Query";
    static constexpr std::uint16_t A2S_APPID = static_cast<std::uint16_t>(0xfffe);
    static constexpr std::uint16_t A2S_PACKET_SIZE = static_cast<std::uint16_t>(0x4e0);
    static constexpr std::string_view GAME_DIR = "starbound";
    static constexpr std::string_view GAME_DESC = "Starbound";
    static constexpr std::chrono::milliseconds CHALLENGE_CHECK_INTERVAL{30000};
    static constexpr std::chrono::milliseconds RESPONSE_CACHE_TIME{5000};

    [[nodiscard]] std::expected<void, StarException> send_to_(HostAddressWithPort const& address,
                                                              DataStreamBuffer const& ds);
    [[nodiscard]] std::expected<void, StarException>
    process_packet_(HostAddressWithPort const& address, std::span<std::uint8_t const> data);
    [[nodiscard]] std::expected<void, StarException> build_player_response_();
    [[nodiscard]] std::expected<void, StarException> build_rule_response_();
    [[nodiscard]] std::expected<void, StarException>
    send_challenge_(HostAddressWithPort const& address);
    void prune_challenges_();
    [[nodiscard]] std::expected<String, StarException> server_world_names_();

    std::reference_wrapper<UniverseServer> universe_;
    std::unique_ptr<UdpServer> queryServer_;
    std::stop_source stopSource_{std::nostopstate};
    DataStreamBuffer playersResponse_;
    DataStreamBuffer rulesResponse_;
    DataStreamBuffer generalResponse_;

    using Timestamp = server_query::Timestamp;
    struct RequestChallenge {
        Timestamp issued;
        std::int32_t value;
    };
    std::uint8_t maxPlayers_;
    String serverName_;
    HashMap<HostAddress, RequestChallenge> validChallenges_;
    Timestamp lastChallengeCheck_;
    std::optional<Timestamp> lastPlayersResponse_;
    bool rulesReady_ = false;
};

}  // namespace Star
