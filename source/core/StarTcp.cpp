#ifdef STAR_SYSTEM_FAMILY_WINDOWS
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#endif

import std;
import star.format;
import star.output_proxy;
import star.io_device;
import star.string;
import star.host_address;
import star.thread;
import star.socket;
import star.tcp;
import star.logging;
import star.net_impl;

namespace Star {

std::expected<std::unique_ptr<TcpSocket>, StarException>
TcpSocket::connect_to(HostAddressWithPort const& address) {
    auto socket = std::make_unique<TcpSocket>(ConstructionKey{}, address.address().mode());
    if (auto status = socket->initialize(SocketType::Tcp); !status)
        return std::unexpected(std::move(status.error()));
    if (auto status = socket->connect_(address); !status)
        return std::unexpected(std::move(status.error()));
    return socket;
}

std::expected<std::unique_ptr<TcpSocket>, StarException>
TcpSocket::listen(Logger& logger, HostAddressWithPort const& address) {
    auto socket = std::make_unique<TcpSocket>(ConstructionKey{}, address.address().mode());
    if (auto status = socket->initialize_listener_(logger, address); !status)
        return std::unexpected(std::move(status.error()));
    return socket;
}

std::expected<std::unique_ptr<TcpSocket>, StarException> TcpSocket::accept(Logger& logger) {
    std::shared_lock locker(mutex);

    if (socketMode != SocketMode::Bound)
        return std::unexpected(SocketClosedException("TcpSocket not bound in TcpSocket::accept"));

    sockaddr_storage storage;
    socklen_t length = sizeof(storage);
    SocketHandle accepted(
        ::accept(impl->socketDesc, reinterpret_cast<sockaddr*>(&storage), &length));

    if (invalid_socket_descriptor(accepted.get())) {
        int error = last_socket_error();
        if (is_interrupted(error) || would_block(error))
            return std::unique_ptr<TcpSocket>{};
        return std::unexpected(
            NetworkException::format("Cannot accept connection: {}", socket_error_message(error)));
    }

    auto remote = address_from_native(storage, length, native_address_family(networkMode));
    if (!remote)
        return std::unexpected(std::move(remote.error()));

    auto socketImpl = std::make_shared<SocketImpl>();
    socketImpl->socketDesc = accepted.release();
#if defined STAR_SYSTEM_MACOS || defined STAR_SYSTEM_FREEBSD
    // Don't generate sigpipe
    if (auto status = socketImpl->set_option(SOL_SOCKET, SO_NOSIGPIPE, 1); !status)
        return std::unexpected(std::move(status.error()));
#endif

    auto socket =
        std::make_unique<TcpSocket>(ConstructionKey{}, networkMode, std::move(socketImpl));
    if (auto status = socket->configure(); !status)
        return std::unexpected(std::move(status.error()));

    socket->localAddress = localAddress;
    socket->remoteAddress_ = *remote;
    if (auto status =
            logger.debug("accept from {} ({})", socket->remoteAddress_, socket->impl->socketDesc);
        !status)
        return std::unexpected(std::move(status.error()));

    return socket;
}

std::expected<void, StarException> TcpSocket::set_no_delay(bool noDelay) {
    std::shared_lock locker(mutex);
    if (auto status = check_open("TcpSocket::set_no_delay"); !status)
        return status;

    return impl->set_option(IPPROTO_TCP, TCP_NODELAY, noDelay ? 1 : 0);
}

std::expected<std::size_t, StarException> TcpSocket::receive(std::span<char> data) {
    std::shared_lock locker(mutex);
    if (auto status = check_open("TcpSocket::receive"); !status)
        return std::unexpected(std::move(status.error()));

    int flags = 0;
#ifdef STAR_SYSTEM_LINUX
    // Don't generate sigpipe
    flags |= MSG_NOSIGNAL;
#endif

    auto received = ::recv(impl->socketDesc, data.data(), data.size(), flags);
    if (received < 0) {
        int error = last_socket_error();
        if (socketMode == SocketMode::Shutdown) {
            return std::unexpected(SocketClosedException("Connection closed"));
        } else if (is_connection_reset(error)) {
            do_shutdown();
            return std::unexpected(SocketClosedException("Connection reset"));
        } else if (is_interrupted(error) || would_block(error)) {
            return 0;
        } else {
            return std::unexpected(
                NetworkException::format("tcp recv error: {}", socket_error_message(error)));
        }
    } else if (received == 0 && !data.empty()) {
        do_shutdown();
    }

    return received;
}

std::expected<std::size_t, StarException> TcpSocket::send(std::span<char const> data) {
    std::shared_lock locker(mutex);
    if (auto status = check_open("TcpSocket::send"); !status)
        return std::unexpected(std::move(status.error()));

    int flags = 0;
#ifdef STAR_SYSTEM_LINUX
    // Don't generate sigpipe
    flags |= MSG_NOSIGNAL;
#endif

    auto sent = ::send(impl->socketDesc, data.data(), data.size(), flags);
    if (sent < 0) {
        int error = last_socket_error();
        if (socketMode == SocketMode::Shutdown) {
            return std::unexpected(SocketClosedException("Connection closed"));
        } else if (is_connection_reset(error)) {
            do_shutdown();
            return std::unexpected(SocketClosedException("Connection reset"));
        } else if (is_interrupted(error) || would_block(error)) {
            return 0;
        } else {
            return std::unexpected(
                NetworkException::format("tcp send error: {}", socket_error_message(error)));
        }
    }

    return sent;
}

HostAddressWithPort TcpSocket::local_address() const {
    std::shared_lock locker(mutex);
    return localAddress;
}

HostAddressWithPort TcpSocket::remote_address() const {
    std::shared_lock locker(mutex);
    return remoteAddress_;
}

TcpSocket::TcpSocket(ConstructionKey, NetworkMode networkMode) : Socket(networkMode) {}

TcpSocket::TcpSocket(ConstructionKey, NetworkMode networkMode, std::shared_ptr<SocketImpl> impl)
    : Socket(networkMode, std::move(impl), SocketMode::Connected) {}

std::expected<void, StarException>
TcpSocket::initialize_listener_(Logger& logger, HostAddressWithPort const& address) {
    if (auto status = initialize(SocketType::Tcp); !status)
        return status;
    if (auto status = bind(logger, address); !status)
        return status;
    return Socket::listen(32);
}

std::expected<void, StarException> TcpSocket::connect_(HostAddressWithPort const& address) {
    std::unique_lock locker(mutex);
    if (auto status = check_open("TcpSocket::connect"); !status)
        return status;

    if (networkMode != address.address().mode())
        return std::unexpected(
            NetworkException("Socket address type mismatch between address and socket."));

    sockaddr_storage storage;
    auto length = native_from_address(address, storage);
    if (::connect(impl->socketDesc, reinterpret_cast<sockaddr const*>(&storage), length) < 0) {
        int error = last_socket_error();
        return std::unexpected(NetworkException::format("cannot connect to {}: {}", address,
                                                        socket_error_message(error)));
    }

#if defined STAR_SYSTEM_MACOS || defined STAR_SYSTEM_FREEBSD
    // Don't generate sigpipe
    if (auto status = impl->set_option(SOL_SOCKET, SO_NOSIGPIPE, 1); !status)
        return std::unexpected(std::move(status.error()));
#endif

    socketMode = SocketMode::Connected;
    remoteAddress_ = address;
    return {};
}

TcpServer::TcpServer(ConstructionKey, Logger& logger, NetworkMode networkMode)
    : logger_(logger),
      listenSocket_(TcpSocket::ConstructionKey{}, networkMode) {}

std::expected<std::unique_ptr<TcpServer>, StarException>
TcpServer::create(Logger& logger, HostAddressWithPort const& address) {
    auto server = std::make_unique<TcpServer>(ConstructionKey{}, logger, address.address().mode());
    auto& socket = server->listenSocket_;
    if (auto status = socket.initialize_listener_(logger, address); !status)
        return std::unexpected(std::move(status.error()));
    if (auto status = socket.set_non_blocking(true); !status)
        return std::unexpected(std::move(status.error()));
    if (auto status = logger.debug("TcpServer listening on: {}", address); !status)
        return std::unexpected(std::move(status.error()));
    return server;
}

std::expected<std::unique_ptr<TcpServer>, StarException> TcpServer::create(Logger& logger,
                                                                           std::uint16_t port) {
    return create(logger, HostAddressWithPort(HostAddress(), port));
}

TcpServer::~TcpServer() {
    if (auto status = stop(); !status) {
        if (auto logged =
                logger_.error("TcpServer shutdown failed: {}",
                              Star::output_exception(ExceptionDiagnostic(status.error()), true));
            !logged)
            EmergencyLog::error("TcpServer shutdown diagnostic failed: {}",
                                Star::output_exception(ExceptionDiagnostic(logged.error()), true));
    }
    if (!is_closed())
        Star::fatal_error("Cannot destroy a TCP server with an unjoined callback thread", false);
}

std::expected<void, StarException> TcpServer::stop() {
    listenSocket_.shutdown();
    std::expected<void, StarException> status;
    // Keep the control block in place on native join failure so stop() can retry.
    if (!callbackThread_.is_finished())
        status = callbackThread_.finish();
    listenSocket_.close();
    if (!status)
        return std::unexpected(std::move(status.error()));
    return {};
}

bool TcpServer::is_listening() const {
    return listenSocket_.is_active();
}

bool TcpServer::is_closed() const {
    return !listenSocket_.is_open() && callbackThread_.is_finished();
}

std::expected<std::unique_ptr<TcpSocket>, StarException> TcpServer::accept(unsigned timeout) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout);
    std::lock_guard locker(mutex_);
    if (auto status = listenSocket_.wait_for_data(false, deadline); !status)
        return std::unexpected(std::move(status.error()));
    auto socket = listenSocket_.accept(logger_);
    if (!socket && socket.error().is<SocketClosedException>())
        return std::unique_ptr<TcpSocket>{};
    return socket;
}

std::expected<void, StarException> TcpServer::set_accept_callback(AcceptCallback callback,
                                                                  unsigned timeout) {
    std::lock_guard locker(mutex_);
    if (!callback)
        return std::unexpected(NetworkException("Cannot install an empty TCP accept callback"));
    callback_.swap(callback);
    if (listenSocket_.is_active() && !callbackThread_) {
        auto thread = Thread::
            invoke("TcpServer::accept_callback",
                   [this, timeout]() -> std::expected<void, StarException> {
                       while (true) {
                           auto connection = accept(timeout);
                           if (!connection) {
                               if (auto logged =
                                       logger_
                                           .error("TcpServer caught error accepting connection {}",
                                                  Star::output_exception(ExceptionDiagnostic(
                                                                             connection.error()),
                                                                         false));
                                   !logged) {
                                   listenSocket_.close();
                                   return std::unexpected(std::move(logged.error()));
                               }
                           } else if (*connection) {
                               // The sole listener owns the active target. A concurrent or
                               // reentrant install takes effect on the next connection.
                               AcceptCallback active;
                               {
                                   std::lock_guard lock(mutex_);
                                   active.swap(callback_);
                               }
                               auto status = active(std::move(*connection));
                               {
                                   std::lock_guard lock(mutex_);
                                   if (!callback_)
                                       active.swap(callback_);
                               }
                               if (!status) {
                                   auto logged =
                                       logger_.error("TcpServer will close, listener callback "
                                                     "failed: {}",
                                                     Star::output_exception(ExceptionDiagnostic(
                                                                                status.error()),
                                                                            true));
                                   listenSocket_.close();
                                   if (!logged)
                                       return std::unexpected(std::move(logged.error()));
                                   return {};
                               }
                           }
                           if (!listenSocket_.is_active())
                               return {};
                       }
                   });
        if (!thread)
            return std::unexpected(std::move(thread.error()));
        callbackThread_ = std::move(*thread);
    }
    return {};
}

}  // namespace Star
