module star.server_rcon;

import std;
import star.bytes;
import star.configuration;
import star.data_stream;
import star.data_stream_devices;
import star.format;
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

std::expected<std::shared_ptr<ServerRconClient>, StarException>
ServerRconClient::create(UniverseServer& universe, std::unique_ptr<TcpSocket> socket,
                         unsigned timeoutMs) {
    auto configuration = universe.root().configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto password = (*configuration)->get("rconServerPassword");
    if (!password)
        return std::unexpected(std::move(password.error()));
    auto text = password->to_string();
    if (!text)
        return std::unexpected(std::move(text.error()));
    if (auto configured = socket->set_non_blocking(true); !configured)
        return std::unexpected(std::move(configured.error()));
    return std::make_shared<ServerRconClient>(ConstructionKey{}, universe, std::move(socket),
                                              std::move(*text),
                                              std::chrono::milliseconds(timeoutMs));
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
        auto broadcast = universe_.get().admin_broadcast(commandLine);
        if (!broadcast)
            return std::unexpected(std::move(broadcast.error()));
        return ServerCommandResult(String(Star::format("OK: said {}", commandLine)));
    } else if (command == "stop") {
        auto stopped = universe_.get().stop();
        if (!stopped)
            return std::unexpected(std::move(stopped.error()));
        return ServerCommandResult(String("OK: shutting down"));
    }
    return universe_.get().admin_command(command, commandLine);
}

std::chrono::steady_clock::time_point ServerRconClient::io_deadline_() const {
    return timeout_.count() ? std::chrono::steady_clock::now() + timeout_
                            : std::chrono::steady_clock::time_point::max();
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
        if (!deadline)
            deadline = io_deadline_();
        auto now = std::chrono::steady_clock::now();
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
    auto header = response_ << static_cast<std::uint32_t>(str.size() + 10) << requestId << cmd;
    if (!header)
        return std::unexpected(std::move(header.error()));
    if (!str.empty()) {
        auto data = response_.write_data(std::span(str));
        if (!data)
            return std::unexpected(std::move(data.error()));
    }
    auto terminator = response_ << std::uint8_t{0} << std::uint8_t{0};
    if (!terminator)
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
        if (!deadline)
            deadline = io_deadline_();
        if (!socket_->is_active() || std::chrono::steady_clock::now() >= *deadline)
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
    auto cursor = *begin;
    // Preserve code-point chunk boundaries and the packet for an empty response.
    do {
        auto first = cursor;
        std::size_t count = 0;
        while (cursor != response.end() && count < MAX_PACKET_SIZE) {
            ++cursor;
            ++count;
        }
        auto sent = send_(requestId, SERVERDATA_RESPONSE_VALUE,
                          std::string_view(first.base(), cursor.base()));
        if (!sent)
            return std::unexpected(std::move(sent.error()));
    } while (cursor != response.end());
    return {};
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
    auto prefix = receive_(4);
    if (!prefix)
        return std::unexpected(std::move(prefix.error()));
    auto size = request_.read<std::uint32_t>();
    if (!size)
        return std::unexpected(std::move(size.error()));
    auto payload = receive_(*size);
    if (!payload)
        return std::unexpected(std::move(payload.error()));
    std::uint32_t requestId, cmd;
    auto header = request_ >> requestId >> cmd;
    if (!header)
        return std::unexpected(std::move(header.error()));

    switch (cmd) {
        case SERVERDATA_AUTH:
            {
                String password;
                auto decoded = request_ >> password;
                if (!decoded)
                    return std::unexpected(std::move(decoded.error()));
                authed_ = false;
                if (!rconPassword_.empty()) {
                    auto matches = rconPassword_.equals(password);
                    if (!matches)
                        return std::unexpected(std::move(matches.error()));
                    authed_ = *matches;
                }
                if (authed_) {
                    auto response = send_(requestId, SERVERDATA_RESPONSE_VALUE);
                    if (!response)
                        return std::unexpected(std::move(response.error()));
                    response = send_(requestId, SERVERDATA_AUTH_RESPONSE);
                    if (!response)
                        return std::unexpected(std::move(response.error()));
                } else {
                    auto response = send_auth_failure_();
                    if (!response)
                        return std::unexpected(std::move(response.error()));
                }
                break;
            }
        case SERVERDATA_EXEC_COMMAND:
            if (authed_) {
                String command;
                auto decoded = request_ >> command;
                if (!decoded)
                    return std::unexpected(std::move(decoded.error()));
                auto logged =
                    universe_.get().root().logger().info("RCON {}: {}", socket_->remote_address(),
                                                         command);
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
                // Keep the original wire text for diagnostics without copying it before extraction.
                auto original = std::string_view(
                    request_.span().subspan(2 * sizeof(std::uint32_t), command.utf8_size()));
                auto result = handle_command_(std::move(command));
                if (!result) {
                    auto response =
                        send_command_response_(requestId,
                                               Star::
                                                   format("RCON: Error executing: {}: {}", original,
                                                          Star::
                                                              output_exception(ExceptionDiagnostic(
                                                                                   result.error()),
                                                                               true)));
                    if (!response)
                        return std::unexpected(std::move(response.error()));
                } else if (std::holds_alternative<String>(*result)) {
                    auto response = send_command_response_(requestId, std::get<String>(*result));
                    if (!response)
                        return std::unexpected(std::move(response.error()));
                } else {
                    commandPromises_[requestId] = std::get<RpcPromise<String>>(std::move(*result));
                }
            } else {
                auto response = send_auth_failure_();
                if (!response)
                    return std::unexpected(std::move(response.error()));
            }
            break;
        default:
            {
                auto response =
                    send_command_response_(requestId, Star::format("Unknown request {:06x}", cmd));
                if (!response)
                    return std::unexpected(std::move(response.error()));
            }
    }
    return {};
}

std::expected<void, StarException> ServerRconClient::flush_replies_() {
    for (auto it = commandPromises_.begin(); it != commandPromises_.end();) {
        auto const& [requestId, promise] = *it;
        auto status = promise.status();
        if (!status)
            return std::unexpected(std::move(status.error()));
        if (*status == RpcPromiseStatus::Pending) {
            ++it;
            continue;
        }
        std::expected<void, StarException> response;
        if (*status == RpcPromiseStatus::Succeeded) {
            auto result = promise.result();
            if (!result)
                return std::unexpected(std::move(result.error()));
            if (!*result)
                return std::unexpected(
                    StarException("RCON command promise completed without a result"));
            response = send_command_response_(requestId, **result);
        } else {
            auto error = promise.error();
            if (!error)
                return std::unexpected(std::move(error.error()));
            if (!*error)
                return std::unexpected(
                    StarException("RCON command promise failed without an error"));
            response =
                send_command_response_(requestId,
                                       Star::format("RCON: Command promise failed: {}", **error));
        }
        if (!response)
            return std::unexpected(std::move(response.error()));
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
                auto logged =
                    universe_.get()
                        .root()
                        .logger()
                        .error("ServerRconClient error: {}",
                               Star::output_exception(ExceptionDiagnostic(request.error()), false));
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
            }
            break;
        }
    }
    return {};
}

std::expected<std::unique_ptr<ServerRconThread>, StarException>
ServerRconThread::create(UniverseServer& universe, HostAddressWithPort const& address) {
    auto server = TcpServer::create(universe.root().logger(), address);
    if (!server)
        return std::unexpected(std::move(server.error()));
    auto configuration = universe.root().configuration();
    if (!configuration)
        return std::unexpected(std::move(configuration.error()));
    auto password = (*configuration)->get("rconServerPassword");
    if (!password)
        return std::unexpected(std::move(password.error()));
    auto text = password->to_string();
    if (!text)
        return std::unexpected(std::move(text.error()));
    if (text->empty()) {
        auto logged = universe.root().logger().warn(
            "rconServerPassword is not configured requests will NOT be processed");
        if (!logged)
            return std::unexpected(std::move(logged.error()));
    }
    return std::make_unique<ServerRconThread>(ConstructionKey{}, universe, std::move(*server));
}

ServerRconThread::ServerRconThread(ConstructionKey, UniverseServer& universe,
                                   std::unique_ptr<TcpServer> server)
    : Thread("RconServer"),
      universe_(universe),
      rconServer_(std::move(server)) {}

ServerRconThread::~ServerRconThread() {
    if (auto stopped = stop(); !stopped)
        EmergencyLog::error("RCON server stop failed: {}", stopped.error().what());
    if (auto joined = join(); !joined)
        EmergencyLog::error("RCON server shutdown failed: {}", joined.error().what());
    if (!is_joined())
        Star::fatal_error("Cannot destroy an RCON server with an unjoined native worker", false);
}

void ServerRconThread::clear_clients_(bool all) {
    std::lock_guard lock(clientsMutex_);
    for (auto it = clients_.begin(); it != clients_.end();) {
        auto const& pair = *it;
        auto const& client = pair.second;
        if (all)
            client->stop();
        else if (!client->is_running()) {
            it = clients_.erase(it);
            continue;
        }
        ++it;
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
    {
        // Serialize the stop transition with accepted-client publication.
        std::lock_guard lock(clientsMutex_);
        stopSource_.request_stop();
    }
    auto stopped = rconServer_->stop();
    clear_clients_(true);
    return stopped;
}

std::expected<void, StarException> ServerRconThread::run() {
    auto stopToken = stopSource_.get_token();
    auto loop = [this, stopToken]() -> std::expected<void, StarException> {
        auto configuration = universe_.get().root().configuration();
        if (!configuration)
            return std::unexpected(std::move(configuration.error()));
        auto setting = (*configuration)->get("rconServerTimeout");
        if (!setting)
            return std::unexpected(std::move(setting.error()));
        auto timeout = setting->to_int();
        if (!timeout)
            return std::unexpected(std::move(timeout.error()));
        while (!stopToken.stop_requested()) {
            auto client = rconServer_->accept(100);
            if (!client)
                return std::unexpected(std::move(client.error()));
            if (!*client)
                continue;
            if (stopToken.stop_requested())
                break;
            auto remoteAddress = (*client)->remote_address().address();
            auto rconClient = ServerRconClient::create(universe_.get(), std::move(*client),
                                                       static_cast<unsigned>(*timeout));
            if (!rconClient)
                return std::unexpected(std::move(rconClient.error()));
            auto started = (*rconClient)->start();
            if (!started)
                return std::unexpected(std::move(started.error()));
            {
                std::lock_guard lock(clientsMutex_);
                if (stopToken.stop_requested())
                    break;
                clients_[std::move(remoteAddress)] = std::move(*rconClient);
            }
            clear_clients_();
        }
        return {};
    };
    if (auto result = loop(); !result) {
        auto logged = universe_.get().root().logger().error("ServerRconThread error: {}",
                                                            result.error().what());
        if (!logged)
            return std::unexpected(std::move(logged.error()));
    }
    return {};
}

}  // namespace Star
