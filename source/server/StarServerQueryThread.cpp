module star.server_query;

import std;
import star.bytes;
import star.configuration;
import star.data_stream;
import star.data_stream_devices;
import star.format;
import star.json;
import star.json_schema;
import star.host_address;
import star.list;
import star.logging;
import star.output_proxy;
import star.random;
import star.root;
import star.socket;
import star.string;
import star.thread;
import star.udp;
import star.universe_server;
import star.version;
import star.warping;

namespace Star {
namespace {
constexpr std::uint32_t A2S_HEAD_INT = 0xffffffff;
constexpr std::uint8_t A2S_PLAYER_REPLY = 0x44;

auto query_time() {
    using namespace std::chrono;
    return time_point_cast<milliseconds>(steady_clock::now() + microseconds(500));
}
}  // namespace

std::expected<std::unique_ptr<ServerQueryThread>, StarException>
ServerQueryThread::create(UniverseServer& universe, HostAddressWithPort const& bindAddress) {
    auto server = UdpServer::create(universe.root().logger(), bindAddress);
    if (!server)
        return std::unexpected(std::move(server.error()));
    auto configuration = universe.root().configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    struct QuerySettings {
        std::uint64_t maxPlayers;
        String serverName;
    } settings;
    static constexpr auto SPEC =
        json_read_schema(json_fields::read_required("maxPlayers", &QuerySettings::maxPlayers),
                         json_fields::read_required("serverName", &QuerySettings::serverName));
    if (auto read = SPEC.read_into((*configuration)->current_configuration(), settings); !read)
        return std::unexpected(std::move(read.error()));
    return std::unique_ptr<ServerQueryThread>(
        new ServerQueryThread(universe, std::move(*server),
                              server_query::player_count(settings.maxPlayers),
                              std::move(settings.serverName)));
}

ServerQueryThread::ServerQueryThread(UniverseServer& universe, std::unique_ptr<UdpServer> server,
                                     std::uint8_t maxPlayers, String serverName)
    : Thread("QueryServer"),
      universe_(universe),
      queryServer_(std::move(server)),
      playersResponse_(A2S_PACKET_SIZE),
      rulesResponse_(A2S_PACKET_SIZE),
      generalResponse_(A2S_PACKET_SIZE),
      maxPlayers_(maxPlayers),
      serverName_(std::move(serverName)),
      lastChallengeCheck_(query_time()) {
    for (DataStreamBuffer& response : {std::ref(rulesResponse_), std::ref(generalResponse_)}) {
        response.set_byte_order(ByteOrder::LittleEndian);
        response.set_null_terminated_strings(true);
    }
}

ServerQueryThread::~ServerQueryThread() {
    stop();
    if (auto joined = join(); !joined)
        EmergencyLog::error("Query server shutdown failed: {}", joined.error().what());
    if (!is_joined())
        Star::fatal_error("Cannot destroy a query server with an unjoined native worker", false);
}

std::expected<void, StarException> ServerQueryThread::start() {
    // A completed but unjoined run still owns its cancellation state.
    if (!is_joined())
        return {};
    stopSource_ = std::stop_source{};
    auto started = Thread::start();
    if (!started) {
        stopSource_.request_stop();
        return std::unexpected(std::move(started.error()));
    }
    return {};
}

void ServerQueryThread::stop() {
    stopSource_.request_stop();
    queryServer_->close();
}

std::expected<void, StarException> ServerQueryThread::send_to_(HostAddressWithPort const& address,
                                                               DataStreamBuffer const& ds) {
    if (auto sent = queryServer_->send(address, ds.span()); !sent)
        return std::unexpected(std::move(sent.error()));
    return {};
}

std::expected<String, StarException> ServerQueryThread::server_world_names_() {
    auto activeWorlds = universe_.get().active_worlds();
    if (!activeWorlds)
        return std::unexpected(std::move(activeWorlds.error()));
    if (activeWorlds->empty())
        return String("Unknown");
    StringList names;
    for (auto const& world : *activeWorlds) {
        auto name = Star::print_world_id(world);
        if (!name)
            return name;
        names.push_back(std::move(*name));
    }
    return names.join(",");
}

std::expected<void, StarException>
ServerQueryThread::process_packet_(HostAddressWithPort const& address,
                                   std::span<std::uint8_t const> buf) {
    if (buf.size() < 5 || buf[0] != 0xff || buf[1] != 0xff || buf[2] != 0xff || buf[3] != 0xff) {
        return {};
    }

    // Process packet
    switch (buf[4]) {
        case A2S_INFO_REQUEST:
            {
                // Exclude the trailing byte, preserving the existing accepted payload.
                if (buf.size() != A2S_INFO_REQUEST_STRING.size() + 6 ||
                    !std::ranges::equal(buf.subspan(5, A2S_INFO_REQUEST_STRING.size()),
                                        A2S_INFO_REQUEST_STRING))
                    return {};

                auto worlds = server_world_names_();
                if (!worlds)
                    return std::unexpected(std::move(worlds.error()));
                auto count = server_query::player_count(universe_.get().number_of_clients());
                generalResponse_.clear();
                if (auto response = generalResponse_
                                    << A2S_HEAD_INT << A2S_INFO_REPLY << A2S_VERSION << serverName_
                                    << *worlds << GAME_DIR << GAME_DESC
                                    << A2S_APPID  // Should be SteamAppId but this isn't a short :(
                                    << count << maxPlayers_
                                    << static_cast<std::uint8_t>(0x00)  // bots
                                    << A2S_TYPE_DEDICATED               // dedicated
#ifdef STAR_SYSTEM_FAMILY_WINDOWS
                                    << A2S_ENV_WINDOWS  // os
#elif defined(STAR_SYSTEM_MACOS)
                                    << A2S_ENV_MAC  // os
#else
                                    << A2S_ENV_LINUX  // os
#endif
                                    << false << A2S_VAC_OFF
                                    << BASE_GAME_VERSION
                                    // No published TCP endpoint: omit the optional game port.
                                    << std::uint8_t{0};
                    !response)
                    return std::unexpected(std::move(response.error()));
                return send_to_(address, generalResponse_);
            }
        case A2S_CHALLENGE_REQUEST:
            return send_challenge_(address);
        case A2S_PLAYER_REQUEST:
        case A2S_RULES_REQUEST:
            {
                if (buf.size() != 9)
                    return {};
                std::int32_t challenge;
                std::memcpy(&challenge, buf.data() + 5, sizeof(challenge));
                challenge = to_little_endian(challenge);
                if (challenge == -1)
                    return send_challenge_(address);
                auto known = validChallenges_.find(address.address());
                if (known == validChallenges_.end() || known->second.value != challenge)
                    return {};

                bool players = buf[4] == A2S_PLAYER_REQUEST;
                if (auto built = players ? build_player_response_() : build_rule_response_();
                    !built)
                    return built;
                return send_to_(address, players ? playersResponse_ : rulesResponse_);
            }
        default:
            return {};
    }
}

std::expected<void, StarException> ServerQueryThread::build_player_response_() {
    auto now = query_time();
    if (lastPlayersResponse_ && now < *lastPlayersResponse_ + RESPONSE_CACHE_TIME)
        return {};
    auto players = universe_.get().query_players(server_query::MAX_PLAYERS);
    if (!players)
        return std::unexpected(std::move(players.error()));
    auto written = server_query::write_players(playersResponse_, *players, now);
    if (written)
        lastPlayersResponse_ = now;
    return written;
}

std::expected<void, StarException> server_query::write_players(DataStreamBuffer& response,
                                                               std::span<Player const> players,
                                                               Timestamp now) {
    auto count = player_count(players.size());
    response.clear();
    response.set_byte_order(ByteOrder::LittleEndian);
    response.set_null_terminated_strings(true);
    if (auto header = response << A2S_HEAD_INT << A2S_PLAYER_REPLY << count; !header)
        return std::unexpected(std::move(header.error()));
    std::uint8_t i = 0;
    for (auto const& [name, created] : players.first(count)) {
        auto timeConnected = static_cast<float>((now - created).count()) / 1000.f;
        if (auto player = response << i++ << name << std::int32_t{0} << timeConnected; !player)
            return std::unexpected(std::move(player.error()));
    }
    return {};
}

std::expected<void, StarException> ServerQueryThread::build_rule_response_() {
    if (rulesReady_)
        return {};
    rulesResponse_.clear();
    if (auto rules = rulesResponse_ << A2S_HEAD_INT << A2S_RULES_REPLY << std::uint16_t{1}
                                    << "plugins" << std::string_view("none");
        !rules)
        return std::unexpected(std::move(rules.error()));
    rulesReady_ = true;
    return {};
}

std::expected<void, StarException>
ServerQueryThread::send_challenge_(HostAddressWithPort const& address) {
    auto challenge = universe_.get().root().random().next_i32();
    validChallenges_.insert_or_assign(address.address(), RequestChallenge{query_time(), challenge});
    generalResponse_.clear();
    if (auto response = generalResponse_ << A2S_HEAD_INT << A2S_CHALLENGE_RESPONSE << challenge;
        !response)
        return std::unexpected(std::move(response.error()));
    return send_to_(address, generalResponse_);
}

void ServerQueryThread::prune_challenges_() {
    auto now = query_time();
    if (now < lastChallengeCheck_ + CHALLENGE_CHECK_INTERVAL) {
        return;
    }

    auto expire = now - CHALLENGE_CHECK_INTERVAL;
    for (auto it = validChallenges_.begin(); it != validChallenges_.end();) {
        if (it->second.issued < expire)
            it = validChallenges_.erase(it);
        else
            ++it;
    }
    lastChallengeCheck_ = now;
}

std::expected<void, StarException> ServerQueryThread::run() {
    auto stopToken = stopSource_.get_token();
    HostAddressWithPort udpAddress;
    char udpData[MAX_UDP_DATA];
    auto report = [this](StarException const& error) -> std::expected<void, StarException> {
        if (!error.is<SocketClosedException>())
            return universe_.get().root().logger().error("ServerQueryThread error: {}",
                                                         Star::output_exception(ExceptionDiagnostic(
                                                                                    error),
                                                                                true));
        return {};
    };
    while (!stopToken.stop_requested()) {
        auto received = queryServer_->receive(std::ref(udpAddress), std::span(udpData), 100);
        if (!received) {
            if (auto logged = report(received.error()); !logged)
                return logged;
            continue;
        }
        prune_challenges_();
        if (*received != 0) {
            auto processed =
                process_packet_(udpAddress,
                                std::span(reinterpret_cast<std::uint8_t const*>(udpData),
                                          *received));
            if (!processed) {
                if (auto logged = report(processed.error()); !logged)
                    return logged;
            }
        }
    }
    return {};
}

}  // namespace Star
