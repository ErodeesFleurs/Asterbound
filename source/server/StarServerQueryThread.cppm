module;

import std;
import star.data_stream_devices;
import star.format;
import star.host_address;
import star.map;
import star.random;
import star.string;
import star.thread;
import star.udp;
import star.universe_server;

export module star.server_query;

export namespace Star {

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
    static constexpr std::uint8_t A2A_PING_REQUEST = 0x69;
    static constexpr std::uint8_t A2A_PING_REPLY = 0x6a;
    static constexpr std::uint8_t A2S_CHALLENGE_REQUEST = 0x57;
    static constexpr std::uint8_t A2S_CHALLENGE_RESPONSE = 0x41;
    static constexpr std::uint8_t A2S_INFO_REQUEST = 0x54;
    static constexpr std::uint8_t A2S_INFO_REPLY = 0x49;
    static constexpr std::uint8_t A2S_PLAYER_REQUEST = 0x55;
    static constexpr std::uint8_t A2S_PLAYER_REPLY = 0x44;
    static constexpr std::uint8_t A2S_RULES_REQUEST = 0x56;
    static constexpr std::uint8_t A2S_RULES_REPLY = 0x45;
    static constexpr std::uint8_t A2S_VERSION = 0x07;
    static constexpr std::uint8_t A2S_STR_TERM = 0x00;
    static constexpr std::uint8_t A2S_EDF_GID = 0x01;
    static constexpr std::uint8_t A2S_EDF_SID = 0x10;
    static constexpr std::uint8_t A2S_EDF_TAGS = 0x20;
    static constexpr std::uint8_t A2S_EDF_STV = 0x40;
    static constexpr std::uint8_t A2S_EDF_PORT = 0x80;
    static constexpr std::uint8_t A2S_ENV_WINDOWS = 'w';
    static constexpr std::uint8_t A2S_ENV_LINUX = 'l';
    static constexpr std::uint8_t A2S_ENV_MAC = 'm';
    static constexpr std::uint8_t A2S_TYPE_DEDICATED = 'd';
    static constexpr std::uint8_t A2S_TYPE_LISTEN = 'l';
    static constexpr std::uint8_t A2S_TYPE_TV = 'p';
    static constexpr std::uint8_t A2S_VAC_OFF = 0x00;
    static constexpr std::uint8_t A2S_VAC_ON = 0x01;
    static constexpr std::string_view A2S_INFO_REQUEST_STRING = "Source Engine Query";
    static constexpr std::uint16_t A2S_APPID = static_cast<std::uint16_t>(0xfffe);
    static constexpr std::uint16_t A2S_PACKET_SIZE = static_cast<std::uint16_t>(0x4e0);
    static constexpr std::uint32_t A2S_HEAD_INT = 0xffffffff;
    static constexpr std::string_view GAME_DIR = "starbound";
    static constexpr std::string_view GAME_DESC = "Starbound";
    static constexpr std::string_view GAME_TYPE = "SMP";
    static constexpr std::chrono::milliseconds CHALLENGE_CHECK_INTERVAL{30000};
    static constexpr std::chrono::milliseconds RESPONSE_CACHE_TIME{5000};

    [[nodiscard]] std::expected<void, StarException> send_to_(HostAddressWithPort const& address,
                                                              DataStreamBuffer const& ds);
    [[nodiscard]] std::expected<bool, StarException>
    process_packet_(HostAddressWithPort const& address, std::span<std::uint8_t const> data);
    [[nodiscard]] std::expected<void, StarException> build_player_response_();
    [[nodiscard]] std::expected<void, StarException> build_rule_response_();
    bool valid_challenge_(HostAddressWithPort const& address, std::span<std::uint8_t const> data);
    [[nodiscard]] std::expected<void, StarException>
    send_challenge_(HostAddressWithPort const& address);
    void prune_challenges_();
    [[nodiscard]] std::expected<bool, StarException>
    challenge_request_(HostAddressWithPort const& address, std::span<std::uint8_t const> data);

    // Server API
    std::uint8_t server_player_count_();
    bool server_passworded_();
    std::string_view server_plugins_();
    [[nodiscard]] std::expected<String, StarException> server_world_names_();

    std::reference_wrapper<UniverseServer> universe_;
    std::unique_ptr<UdpServer> queryServer_;
    std::stop_source stopSource_{std::nostopstate};
    DataStreamBuffer playersResponse_;
    DataStreamBuffer rulesResponse_;
    DataStreamBuffer generalResponse_;

    class RequestChallenge {
    public:
        explicit RequestChallenge(RandomService& random);
        bool before(std::chrono::time_point<std::chrono::steady_clock,
                                            std::chrono::duration<std::uint64_t, std::milli>>
                        time);
        std::int32_t get_challenge();
    private:
        std::chrono::time_point<std::chrono::steady_clock,
                                std::chrono::duration<std::uint64_t, std::milli>>
            time_;
        std::int32_t challenge_;
    };

    std::uint16_t serverPort_;
    std::uint8_t maxPlayers_;
    String serverName_;
    HashMap<HostAddress, std::shared_ptr<RequestChallenge>> validChallenges_;
    std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>
        lastChallengeCheck_;
    std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>
        lastPlayersResponse_;
    std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>
        lastRulesResponse_;
    std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds> lastActiveTime_;
};

}  // namespace Star
