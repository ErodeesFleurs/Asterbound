module star.server_query;

import std;
import star.bytes;
import star.configuration;
import star.data_stream;
import star.data_stream_devices;
import star.format;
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

std::expected<std::unique_ptr<ServerQueryThread>, StarException>
ServerQueryThread::create(UniverseServer& universe, HostAddressWithPort const& bindAddress) {
    auto server = UdpServer::create(universe.root().logger(), bindAddress);
    if (!server)
        return std::unexpected(std::move(server.error()));
    auto configuration = universe.root().configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto maxPlayers = (*configuration)->get("maxPlayers");
    if (!maxPlayers)
        return std::unexpected(std::move(maxPlayers.error()));
    auto count = maxPlayers->to_uint();
    if (!count)
        return std::unexpected(std::move(count.error()));
    auto name = (*configuration)->get("serverName");
    if (!name)
        return std::unexpected(std::move(name.error()));
    auto text = name->to_string();
    if (!text)
        return std::unexpected(std::move(text.error()));
    return std::unique_ptr<ServerQueryThread>(
        new ServerQueryThread(universe, std::move(*server), *count, std::move(*text)));
}

ServerQueryThread::ServerQueryThread(UniverseServer& universe, std::unique_ptr<UdpServer> server,
                                     std::uint8_t maxPlayers, String serverName)
    : Thread("QueryServer"),
      universe_(universe),
      queryServer_(std::move(server)),
      playersResponse_(A2S_PACKET_SIZE),
      rulesResponse_(A2S_PACKET_SIZE),
      generalResponse_(A2S_PACKET_SIZE),
      serverPort_(0),
      maxPlayers_(maxPlayers),
      serverName_(std::move(serverName)),
      lastChallengeCheck_(std::chrono::time_point_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now() + std::chrono::microseconds(500))),
      lastPlayersResponse_(),
      lastRulesResponse_(),
      lastActiveTime_() {
    playersResponse_.set_byte_order(ByteOrder::LittleEndian);
    playersResponse_.set_null_terminated_strings(true);
    rulesResponse_.set_byte_order(ByteOrder::LittleEndian);
    rulesResponse_.set_null_terminated_strings(true);
    generalResponse_.set_byte_order(ByteOrder::LittleEndian);
    generalResponse_.set_null_terminated_strings(true);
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
    lastActiveTime_ = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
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
    auto sent = queryServer_->send(address, ds.span());
    if (!sent)
        return std::unexpected(std::move(sent.error()));
    return {};
}

std::uint8_t ServerQueryThread::server_player_count_() {
    return universe_.get().number_of_clients();
}

bool ServerQueryThread::server_passworded_() {
    // TODO: implement
    return false;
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
            return std::unexpected(std::move(name.error()));
        names.push_back(std::move(*name));
    }
    return names.join(",");
}

std::string_view ServerQueryThread::server_plugins_() {
    // TODO: implement
    return "none";
}

std::expected<bool, StarException>
ServerQueryThread::process_packet_(HostAddressWithPort const& address,
                                   std::span<std::uint8_t const> buf) {
    if (buf.size() < 5 || buf[0] != 0xff || buf[1] != 0xff || buf[2] != 0xff || buf[3] != 0xff) {
        // short packet or missing header
        return false;
    }

    // Process packet
    switch (buf[4]) {
        case A2S_INFO_REQUEST:
            {
                // Exclude the trailing byte, preserving the existing accepted payload.
                if (buf.size() < 6)
                    return false;
                std::string_view str(reinterpret_cast<char const*>(buf.data() + 5), buf.size() - 6);
                if (str.compare(A2S_INFO_REQUEST_STRING) != 0) {
                    // Invalid request
                    return false;
                }

                auto worlds = server_world_names_();
                if (!worlds)
                    return std::unexpected(std::move(worlds.error()));
                generalResponse_.clear();
                auto response = generalResponse_
                                << A2S_HEAD_INT << A2S_INFO_REPLY << A2S_VERSION << serverName_
                                << *worlds << GAME_DIR << GAME_DESC
                                << A2S_APPID  // Should be SteamAppId but this isn't a short :(
                                << server_player_count_() << maxPlayers_
                                << static_cast<std::uint8_t>(0x00)  // bots
                                << A2S_TYPE_DEDICATED               // dedicated
#ifdef STAR_SYSTEM_FAMILY_WINDOWS
                                << A2S_ENV_WINDOWS  // os
#elif defined(STAR_SYSTEM_MACOS)
                                << A2S_ENV_MAC  // os
#else
                                << A2S_ENV_LINUX  // os
#endif
                                << server_passworded_() << A2S_VAC_OFF  // secure
                                << BASE_GAME_VERSION << A2S_EDF_PORT    // EDF
                                << serverPort_;
                if (!response)
                    return std::unexpected(std::move(response.error()));

                auto sent = send_to_(address, generalResponse_);
                if (!sent)
                    return std::unexpected(std::move(sent.error()));
                return true;
            }
        case A2S_CHALLENGE_REQUEST:
            {
                auto sent = send_challenge_(address);
                if (!sent)
                    return std::unexpected(std::move(sent.error()));
                return true;
            }

        case A2S_PLAYER_REQUEST:
            {
                auto challenge = challenge_request_(address, buf);
                if (!challenge)
                    return std::unexpected(std::move(challenge.error()));
                if (*challenge)
                    return true;

                if (!valid_challenge_(address, buf))
                    return false;

                auto response = build_player_response_();
                if (!response)
                    return std::unexpected(std::move(response.error()));
                auto sent = send_to_(address, playersResponse_);
                if (!sent)
                    return std::unexpected(std::move(sent.error()));
                return true;
            }

        case A2S_RULES_REQUEST:
            {
                auto challenge = challenge_request_(address, buf);
                if (!challenge)
                    return std::unexpected(std::move(challenge.error()));
                if (*challenge)
                    return true;

                if (!valid_challenge_(address, buf))
                    return false;

                auto response = build_rule_response_();
                if (!response)
                    return std::unexpected(std::move(response.error()));
                auto sent = send_to_(address, rulesResponse_);
                if (!sent)
                    return std::unexpected(std::move(sent.error()));
                return true;
            }
    }

    return false;
}

std::expected<void, StarException> ServerQueryThread::build_player_response_() {
    auto now = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    if (now < lastPlayersResponse_ + RESPONSE_CACHE_TIME)
        return {};
    auto clientIds = universe_.get().client_ids_and_creation_time();
    if (!clientIds)
        return std::unexpected(std::move(clientIds.error()));
    std::uint8_t count = static_cast<std::uint8_t>(clientIds->size());
    std::int32_t kills = 0;
    playersResponse_.clear();
    auto header = playersResponse_ << A2S_HEAD_INT << A2S_PLAYER_REPLY << count;
    if (!header)
        return std::unexpected(std::move(header.error()));
    std::uint8_t i = 0;
    for (auto const& pair : *clientIds) {
        auto name = universe_.get().client_nick(pair.first);
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto timeConnected = static_cast<float>((now - pair.second).count()) / 1000.f;
        auto player = playersResponse_ << i++ << *name << kills << timeConnected;
        if (!player)
            return std::unexpected(std::move(player.error()));
    }
    lastPlayersResponse_ = now;
    return {};
}

std::expected<void, StarException> ServerQueryThread::build_rule_response_() {
    auto now = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    if (now < lastRulesResponse_ + RESPONSE_CACHE_TIME)
        return {};
    std::uint16_t count = 1;
    rulesResponse_.clear();
    auto rules = rulesResponse_ << A2S_HEAD_INT << A2S_RULES_REPLY << count << "plugins"
                                << server_plugins_();
    if (!rules)
        return std::unexpected(std::move(rules.error()));
    lastRulesResponse_ = now;
    return {};
}

std::expected<void, StarException>
ServerQueryThread::send_challenge_(HostAddressWithPort const& address) {
    auto challenge = std::make_shared<RequestChallenge>(universe_.get().root().random());
    validChallenges_[address.address()] = challenge;
    generalResponse_.clear();
    auto response = generalResponse_ << A2S_HEAD_INT << A2S_CHALLENGE_RESPONSE
                                     << challenge->get_challenge();
    if (!response)
        return std::unexpected(std::move(response.error()));
    return send_to_(address, generalResponse_);
}

void ServerQueryThread::prune_challenges_() {
    auto now = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    if (now < lastChallengeCheck_ + CHALLENGE_CHECK_INTERVAL) {
        return;
    }

    auto expire = now - CHALLENGE_CHECK_INTERVAL;
    for (auto it = validChallenges_.begin(); it != validChallenges_.end();) {
        if (it->second->before(expire))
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
            auto logged = report(received.error());
            if (!logged)
                return std::unexpected(std::move(logged.error()));
            continue;
        }
        prune_challenges_();
        if (*received != 0) {
            auto processed =
                process_packet_(udpAddress,
                                std::span(reinterpret_cast<std::uint8_t const*>(udpData),
                                          *received));
            if (!processed) {
                auto logged = report(processed.error());
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
            }
        }
    }
    return {};
}

ServerQueryThread::RequestChallenge::RequestChallenge(RandomService& random)
    : time_(std::chrono::time_point_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now() + std::chrono::microseconds(500))),
      challenge_(random.next_i32()) {}

bool ServerQueryThread::RequestChallenge::before(
    std::chrono::time_point<std::chrono::steady_clock,
                            std::chrono::duration<std::uint64_t, std::milli>>
        time) {
    return time_ < time;
}

int ServerQueryThread::RequestChallenge::get_challenge() {
    return challenge_;
}

bool ServerQueryThread::valid_challenge_(HostAddressWithPort const& address,
                                         std::span<std::uint8_t const> b) {
    if (b.size() != 9) {
        // too much or too little data
        return false;
    }

    auto knownChallenge = validChallenges_.find_ref(address.address());
    if (!knownChallenge) {
        // Don't know this source address ignore
        return false;
    }

    std::int32_t challenge = (static_cast<std::int32_t>(b[8]) & 0xff) << 24 |
                             (static_cast<std::int32_t>(b[7]) & 0xff) << 16 |
                             (static_cast<std::int32_t>(b[6]) & 0xff) << 8 |
                             (static_cast<std::int32_t>(b[5]) & 0xff);
    // Note: No byte order swapping needed as protcol performs no conversion
    if (knownChallenge->get()->get_challenge() != challenge) {
        // Challenges didnt match ignore
        return false;
    }

    // All good
    return true;
}

std::expected<bool, StarException>
ServerQueryThread::challenge_request_(HostAddressWithPort const& address,
                                      std::span<std::uint8_t const> buf) {
    if (buf.size() != 9) {
        // too much or too little data
        return false;
    }

    if ((buf[5] == 0xff) && (buf[6] == 0xff) && (buf[7] == 0xff) && (buf[8] == 0xff)) {
        auto sent = send_challenge_(address);
        if (!sent)
            return std::unexpected(std::move(sent.error()));
        return true;
    }

    return false;
}

}  // namespace Star
