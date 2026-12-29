module star.server_rcon;

import std;
import star.bytes;
import star.configuration;
import star.data_stream;
import star.data_stream_devices;
import star.format;
import star.json;
import star.json_schema;
import star.game_types;
import star.message_types;
import star.host_address;
import star.logging;
import star.output_proxy;
import star.rpc_promise;
import star.root;
import star.socket;
import star.string;
import star.tcp;
import star.thread;
import star.universe_server;

namespace Star {

std::expected<std::unique_ptr<ServerRconClient>, StarException>
ServerRconClient::create(UniverseServer& universe, std::unique_ptr<TcpSocket> socket,
                         std::chrono::milliseconds timeout) {
    auto configuration = universe.root().configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto text = (*configuration)->get("rconServerPassword").and_then(&Json::as<String>);
    if (!text)
        return std::unexpected(std::move(text.error()));
    if (auto configured = socket->set_non_blocking(true); !configured)
        return std::unexpected(std::move(configured.error()));
    return std::make_unique<ServerRconClient>(ConstructionKey{}, universe, std::move(socket),
                                              std::move(*text), timeout);
}

ServerRconClient::ServerRconClient(ConstructionKey, UniverseServer& universe,
                                   std::unique_ptr<TcpSocket> socket, String password,
                                   std::chrono::milliseconds timeout)
    : Thread("RconClient"),
      universe_(universe),
      socket_(std::move(socket)),
      timeout_(timeout),
      authed_(false),
      rconPassword_(std::move(password)) {
    request_.set_byte_order(ByteOrder::LittleEndian);
    request_.set_null_terminated_strings(true);
    response_.set_byte_order(ByteOrder::LittleEndian);
}

ServerRconClient::~ServerRconClient() {
    stop();
    if (auto joined = join(); !joined)
        EmergencyLog::error("RCON client shutdown failed: {}", joined.error().what());
    if (!is_joined())
        Star::fatal_error("Cannot destroy an RCON client with an unjoined native worker", false);
}

std::expected<ServerCommandResult, StarException>
ServerRconClient::handle_command_(String commandLine) {
    auto extracted = commandLine.extract();
    if (!extracted)
        return std::unexpected(std::move(extracted.error()));
    auto const& command = *extracted;
    if (command == "echo") {
        return ServerCommandResult(std::move(commandLine));
    } else if (command == "broadcast" || command == "say") {
        if (auto broadcast = universe_.get().admin_broadcast(commandLine); !broadcast)
            return std::unexpected(std::move(broadcast.error()));
        return ServerCommandResult(String(Star::format("OK: said {}", commandLine)));
    } else if (command == "stop") {
        if (auto stopped = universe_.get().stop(); !stopped)
            return std::unexpected(std::move(stopped.error()));
        return ServerCommandResult(String("OK: shutting down"));
    }
    return universe_.get().admin_command(command, commandLine);
}

std::chrono::steady_clock::time_point
ServerRconClient::io_deadline_(std::chrono::steady_clock::time_point now) const {
    return timeout_.count() ? now + timeout_ : std::chrono::steady_clock::time_point::max();
}

std::expected<void, StarException> ServerRconClient::receive_(std::size_t size) {
    // Refuse client-controlled allocation sizes before resizing.
    if (size > MAX_RECEIVE_PACKET_SIZE)
        return std::unexpected(
            OversizedPacket(Star::format("RCON packet of {} bytes is above the {} byte limit", size,
                                         MAX_RECEIVE_PACKET_SIZE)));
    request_.reset(size);
    auto remaining = request_.span();
    std::optional<std::chrono::steady_clock::time_point> deadline;
    while (!remaining.empty()) {
        // Replies have their own buffer: flushing cannot overwrite a partial length or body.
        if (!commandPromises_.empty()) {
            if (auto flushed = flush_replies_(); !flushed)
                return flushed;
        }
        auto received = socket_->receive(remaining);
        if (!received)
            return std::unexpected(std::move(received.error()));
        if (*received) {
            remaining = remaining.subspan(*received);
            deadline.reset();
            continue;
        }
        if (!socket_->is_active())
            return std::unexpected(NoMoreRequests());
        auto now = std::chrono::steady_clock::now();
        if (!deadline)
            deadline = io_deadline_(now);
        if (now >= *deadline)
            return std::unexpected(NoMoreRequests());
        auto wake = commandPromises_.empty()
                        ? *deadline
                        : std::min(*deadline, now + std::chrono::milliseconds(20));
        if (auto waited = socket_->wait_for_data(false, wake); !waited)
            return waited;
    }
    return {};
}

std::expected<void, StarException>
ServerRconClient::send_(std::uint32_t requestId, std::uint32_t cmd, std::string_view str) {
    response_.clear();
    if (auto header = response_ << static_cast<std::uint32_t>(str.size() + 10) << requestId << cmd;
        !header)
        return std::unexpected(std::move(header.error()));
    if (!str.empty()) {
        if (auto data = response_.write_data(std::span(str)); !data)
            return data;
    }
    if (auto terminator = response_ << std::uint8_t{0} << std::uint8_t{0}; !terminator)
        return std::unexpected(std::move(terminator.error()));
    auto remaining = response_.span();
    std::optional<std::chrono::steady_clock::time_point> deadline;
    while (!remaining.empty()) {
        auto sent = socket_->send(remaining);
        if (!sent)
            return std::unexpected(std::move(sent.error()));
        if (*sent) {
            remaining = remaining.subspan(*sent);
            deadline.reset();
            continue;
        }
        auto now = std::chrono::steady_clock::now();
        if (!deadline)
            deadline = io_deadline_(now);
        if (!socket_->is_active() || now >= *deadline)
            return std::unexpected(NetworkException("RCON response write made no progress"));
        if (auto waited = socket_->wait_for_data(true, *deadline); !waited)
            return waited;
    }
    return {};
}

std::expected<void, StarException> ServerRconClient::send_auth_failure_() {
    return send_(SERVERDATA_AUTH_FAILURE, SERVERDATA_AUTH_RESPONSE);
}

std::expected<void, StarException>
ServerRconClient::send_command_response_(std::uint32_t requestId, String const& response) {
    auto begin = response.begin();
    if (!begin)
        return std::unexpected(std::move(begin.error()));
    // begin() validated the whole response. A byte count can prove it fits,
    // but larger replies must still be split by code point.
    auto cursor = *begin;
    auto const end = response.end();
    std::string_view remaining(cursor.base(), end.base());
    while (remaining.size() > MAX_PACKET_SIZE) {
        auto first = cursor.base();
        std::ranges::advance(cursor, MAX_PACKET_SIZE, end);
        if (cursor == end)
            break;
        std::string_view chunk(first, cursor.base());
        if (auto sent = send_(requestId, SERVERDATA_RESPONSE_VALUE, chunk); !sent)
            return sent;
        remaining.remove_prefix(chunk.size());
    }
    return send_(requestId, SERVERDATA_RESPONSE_VALUE, remaining);
}

std::expected<void, StarException> ServerRconClient::start() {
    // Do not replace a source until the previous native run has been joined.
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

void ServerRconClient::stop() {
    stopSource_.request_stop();
    socket_->close();
}

std::expected<void, StarException> ServerRconClient::process_request_() {
    if (auto prefix = receive_(sizeof(std::uint32_t)); !prefix)
        return prefix;
    auto size = request_.read<std::uint32_t>();
    if (!size)
        return std::unexpected(std::move(size.error()));
    if (auto payload = receive_(*size); !payload)
        return payload;
    std::uint32_t requestId, cmd;
    if (auto header = request_ >> requestId >> cmd; !header)
        return std::unexpected(std::move(header.error()));

    switch (cmd) {
        case SERVERDATA_AUTH:
            {
                String password;
                if (auto decoded = request_ >> password; !decoded)
                    return std::unexpected(std::move(decoded.error()));
                authed_ = false;
                if (!rconPassword_.empty()) {
                    auto matches = rconPassword_.equals(password);
                    if (!matches)
                        return std::unexpected(std::move(matches.error()));
                    authed_ = *matches;
                }
                if (!authed_)
                    return send_auth_failure_();
                if (auto ack = send_(requestId, SERVERDATA_RESPONSE_VALUE); !ack)
                    return ack;
                return send_(requestId, SERVERDATA_AUTH_RESPONSE);
            }
        case SERVERDATA_EXEC_COMMAND:
            if (!authed_)
                return send_auth_failure_();
            break;
        default:
            return send_command_response_(requestId, Star::format("Unknown request {:06x}", cmd));
    }

    auto command = request_.read<String>();
    if (!command)
        return std::unexpected(std::move(command.error()));
    if (auto logged = universe_.get().root().logger().info("RCON {}: {}", socket_->remote_address(),
                                                           *command);
        !logged)
        return logged;

    // The request buffer outlives command extraction and synchronous error reporting.
    auto original =
        std::string_view(request_.span().subspan(2 * sizeof(std::uint32_t), command->utf8_size()));
    auto result = handle_command_(std::move(*command));
    if (!result)
        return send_command_response_(requestId,
                                      Star::format("RCON: Error executing: {}: {}", original,
                                                   Star::output_exception(ExceptionDiagnostic(
                                                                              result.error()),
                                                                          true)));
    if (std::holds_alternative<String>(*result))
        return send_command_response_(requestId, std::get<String>(*result));
    commandPromises_.insert_or_assign(requestId, std::get<RpcPromise<String>>(std::move(*result)));
    return {};
}

std::expected<void, StarException> ServerRconClient::flush_replies_() {
    for (auto it = commandPromises_.begin(); it != commandPromises_.end();) {
        auto const& [requestId, promise] = *it;
        auto reply = promise.poll_result();
        if (!reply)
            return std::unexpected(std::move(reply.error()));
        if (!*reply) {
            ++it;
            continue;
        }
        auto const& result = **reply;
        if (auto response =
                result ? send_command_response_(requestId, *result)
                       : send_command_response_(requestId,
                                                Star::format("RCON: Command promise failed: {}",
                                                             result.error()));
            !response)
            return response;
        it = commandPromises_.erase(it);
    }
    return {};
}

std::expected<void, StarException> ServerRconClient::run() {
    auto stopToken = stopSource_.get_token();
    while (!stopToken.stop_requested()) {
        auto request = process_request_();
        if (!request) {
            socket_->close();
            if (!stopToken.stop_requested() && !request.error().is<NoMoreRequests>()) {
                if (auto logged =
                        universe_.get()
                            .root()
                            .logger()
                            .error("ServerRconClient error: {}",
                                   Star::output_exception(ExceptionDiagnostic(request.error()),
                                                          false));
                    !logged)
                    return logged;
            }
            break;
        }
    }
    return {};
}

std::expected<std::unique_ptr<ServerRconThread>, StarException>
ServerRconThread::create(UniverseServer& universe, HostAddressWithPort const& address) {
    auto configuration = universe.root().configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    struct ListenerSettings {
        std::chrono::milliseconds timeout;
        bool passwordEmpty;
    } settings;
    using json_fields::read_required;
    static constexpr auto spec =
        json_read_schema(read_required("rconServerTimeout", &ListenerSettings::timeout,
                                       [](Json const& value)
                                           -> std::expected<std::chrono::milliseconds,
                                                            StarException> {
                                           auto timeout = value.exact_int();
                                           if (!timeout || !std::in_range<unsigned>(*timeout))
                                               return std::unexpected(
                                                   StarException::
                                                       format("rconServerTimeout must be a whole "
                                                              "number of milliseconds between 0 "
                                                              "and {}",
                                                              std::numeric_limits<
                                                                  unsigned>::max()));
                                           return std::chrono::milliseconds(*timeout);
                                       }),
                         read_required("rconServerPassword", &ListenerSettings::passwordEmpty,
                                       [](Json const& value) {
                                           return value.string_ref().transform(
                                               [](auto text) { return text.get().empty(); });
                                       }));
    if (auto read = spec.read_into((*configuration)->current_configuration(), settings); !read)
        return std::unexpected(std::move(read.error()));
    if (settings.passwordEmpty) {
        if (auto logged = universe.root().logger().warn(
                "rconServerPassword is not configured requests will NOT be processed");
            !logged)
            return std::unexpected(std::move(logged.error()));
    }
    auto server = TcpServer::create(universe.root().logger(), address);
    if (!server)
        return std::unexpected(std::move(server.error()));
    return std::make_unique<ServerRconThread>(ConstructionKey{}, universe, std::move(*server),
                                              settings.timeout);
}

ServerRconThread::ServerRconThread(ConstructionKey, UniverseServer& universe,
                                   std::unique_ptr<TcpServer> server,
                                   std::chrono::milliseconds timeout)
    : Thread("RconServer"),
      universe_(universe),
      rconServer_(std::move(server)),
      timeout_(timeout) {}

ServerRconThread::~ServerRconThread() {
    if (auto stopped = stop(); !stopped)
        EmergencyLog::error("RCON server stop failed: {}", stopped.error().what());
    if (auto joined = join(); !joined)
        EmergencyLog::error("RCON server shutdown failed: {}", joined.error().what());
    if (!is_joined())
        Star::fatal_error("Cannot destroy an RCON server with an unjoined native worker", false);
}

void ServerRconThread::reap_clients_() {
    // Destroy and join the removed workers only after releasing the publication lock.
    std::vector<std::unique_ptr<ServerRconClient>> retired;
    std::lock_guard lock(clientsMutex_);
    for (auto it = clients_.begin(); it != clients_.end();) {
        auto& client = it->second;
        if (client->is_running()) {
            ++it;
        } else {
            retired.push_back(std::move(client));
            it = clients_.erase(it);
        }
    }
}

std::expected<void, StarException> ServerRconThread::start() {
    // Do not replace a source until the previous native run has been joined.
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

std::expected<void, StarException> ServerRconThread::stop() {
    decltype(clients_) retired;
    {
        // Serialize the stop transition with accepted-client publication.
        std::lock_guard lock(clientsMutex_);
        stopSource_.request_stop();
        retired.swap(clients_);
    }
    auto stopped = rconServer_->stop();
    // Interrupt every client before joining any of them.
    for (auto const& [address, client] : retired)
        client->stop();
    return stopped;
}

std::expected<void, StarException> ServerRconThread::run() {
    auto stopToken = stopSource_.get_token();
    auto loop = [this, stopToken]() -> std::expected<void, StarException> {
        constexpr auto REAP_INTERVAL = std::chrono::milliseconds(250);
        auto nextReap = std::chrono::steady_clock::now() + REAP_INTERVAL;
        while (!stopToken.stop_requested()) {
            auto client = rconServer_->accept(100);
            if (!client)
                return std::unexpected(std::move(client.error()));
            if (stopToken.stop_requested())
                break;
            // Bound scans under connection churn and keep reaping on an idle listener.
            auto now = std::chrono::steady_clock::now();
            if (now >= nextReap) {
                reap_clients_();
                nextReap = now + REAP_INTERVAL;
            }
            if (!*client)
                continue;
            auto remoteAddress = (*client)->remote_address().address();
            auto rconClient =
                ServerRconClient::create(universe_.get(), std::move(*client), timeout_);
            if (!rconClient)
                return std::unexpected(std::move(rconClient.error()));
            std::lock_guard lock(clientsMutex_);
            if (stopToken.stop_requested())
                break;
            if (auto started = (*rconClient)->start(); !started)
                return started;
            // A displaced client stays in the local owner until after unlock.
            clients_[remoteAddress].swap(*rconClient);
        }
        return {};
    };
    if (auto result = loop(); !result) {
        if (auto logged = universe_.get().root().logger().error("ServerRconThread error: {}",
                                                                result.error().what());
            !logged)
            return logged;
    }
    return {};
}

}  // namespace Star
