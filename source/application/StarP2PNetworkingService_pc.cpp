#ifdef STAR_ENABLE_STEAM_INTEGRATION
#include "steam/steam_api.h"
#include "steam/steam_api_flat.h"
#endif
#ifdef STAR_ENABLE_DISCORD_INTEGRATION
#include "discord/discord.h"
#endif
import std;
import star.format;
import star.string;
import star.list;
import star.logging;
import star.random;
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
import star.p2p_networking_service_pc;
import star.logging;
import star.string;
import star.byte_array;
import star.encode;
import star.data_stream;
import star.uuid;

namespace Star {

#ifdef STAR_ENABLE_DISCORD_INTEGRATION

discord::NetworkChannelId const DiscordMainNetworkChannel = 0;

// SDK callbacks cannot return diagnostics; the owning state carries their errors
// to the application's checked update boundary.
static void recordDiscordCallbackError(PcPlatformServicesState& state, StarException error) {
    auto logged = state.logger.error("{}", error.what());
    if (!logged)
        error = StarException(Star::format("Discord callback logging failed: {}",
                                           logged.error().what()),
                              ExceptionDiagnostic(error));
    state.discordError = std::move(error);
}

static void deleteDiscordLobby(PcPlatformServicesState& state, discord::LobbyId lobbyId) {
    state.discordCore->LobbyManager().DeleteLobby(lobbyId, [lobbyId, &state](discord::Result res) {
        if (res != discord::Result::Ok)
            recordDiscordCallbackError(state,
                                       ApplicationException::
                                           format("Could not delete Discord lobby {} (err {})",
                                                  lobbyId, (int)res));
    });
}

static void disconnectDiscordLobby(PcPlatformServicesState& state, discord::LobbyId lobbyId) {
    state.discordCore->LobbyManager().DisconnectLobby(lobbyId, [lobbyId,
                                                                &state](discord::Result res) {
        if (res != discord::Result::Ok)
            recordDiscordCallbackError(state,
                                       ApplicationException::
                                           format("Could not leave Discord lobby {} (err {})",
                                                  lobbyId, (int)res));
    });
}

#endif

PcP2PNetworkingService::PcP2PNetworkingService(std::shared_ptr<PcPlatformServicesState> state)
    : m_state(std::move(state))
#ifdef STAR_ENABLE_STEAM_INTEGRATION
      ,
      m_callbackConnectionFailure(m_state->steamDispatch, *this,
                                  &PcP2PNetworkingService::steamOnConnectionFailure),
      m_callbackJoinRequested(m_state->steamDispatch, *this,
                              &PcP2PNetworkingService::steamOnJoinRequested),
      m_callbackSessionRequest(m_state->steamDispatch, *this,
                               &PcP2PNetworkingService::steamOnSessionRequest)
#endif
{

#ifdef STAR_ENABLE_DISCORD_INTEGRATION
    if (m_state->discordAvailable) {
        std::lock_guard discordLocker(m_state->discordMutex);
        m_discordLifetime->service = std::ref(*this);

        m_discordPartySize = {};

        m_discordOnActivityJoinToken =
            m_state->discordCore->ActivityManager().OnActivityJoin.Connect(
                [&service = *this](char const* peerId) {
                    if (auto joined = service.queueInvitation(peerId); !joined)
                        service.m_state->discordError = std::move(joined.error());
                });
        m_discordOnActivityRequestToken =
            m_state->discordCore->ActivityManager().OnActivityJoinRequest.Connect(
                [&service = *this](discord::User const& user) {
                    std::lock_guard serviceLocker(service.m_mutex);
                    String userName(std::string_view(user.GetUsername()));
                    if (auto logged =
                            service.m_state->logger.info("Received join request from user '{}'",
                                                         userName);
                        !logged) {
                        service.m_state->discordError = std::move(logged.error());
                        return;
                    }
                    service.m_discordJoinRequests.emplace_back(user.GetId(), std::move(userName));
                });
        m_discordOnReceiveMessage = m_state->discordCore->LobbyManager().OnNetworkMessage.Connect(
            [&service = *this](discord::LobbyId lobby, discord::UserId user,
                               discord::NetworkChannelId channel, std::uint8_t* data,
                               std::uint32_t size) {
                service.discordOnReceiveMessage(lobby, user, channel, {data, size});
            });
        m_discordOnLobbyMemberConnect =
            m_state->discordCore->LobbyManager().OnMemberConnect.Connect(
                [&service = *this](discord::LobbyId lobby, discord::UserId user) {
                    service.discordOnLobbyMemberConnect(lobby, user);
                });
        m_discordOnLobbyMemberUpdate = m_state->discordCore->LobbyManager().OnMemberUpdate.Connect(
            [&service = *this](discord::LobbyId lobby, discord::UserId user) {
                service.discordOnLobbyMemberUpdate(lobby, user);
            });
        m_discordOnLobbyMemberDisconnect =
            m_state->discordCore->LobbyManager().OnMemberDisconnect.Connect(
                [&service = *this](discord::LobbyId lobby, discord::UserId user) {
                    service.discordOnLobbyMemberDisconnect(lobby, user);
                });
    }
#endif
}

PcP2PNetworkingService::~PcP2PNetworkingService() {
#ifdef STAR_ENABLE_DISCORD_INTEGRATION
    if (m_state->discordAvailable) {
        std::lock_guard discordLocker(m_state->discordMutex);
        m_discordLifetime->service.reset();
        for (auto const& entry : m_discordOpenSockets) {
            std::lock_guard socketLocker(entry.second.get().mutex);
            entry.second.get().mode = DiscordSocketMode::Disconnected;
        }
        m_discordOpenSockets.clear();
        if (m_discordServerLobby)
            discordReleaseLobby();

        discordDisconnectCallbacks();
    }
#endif
}

#ifdef STAR_ENABLE_DISCORD_INTEGRATION
void PcP2PNetworkingService::discordDisconnectCallbacks() {
    m_state->discordCore->ActivityManager().OnActivityJoin.Disconnect(
        std::exchange(m_discordOnActivityJoinToken, -1));
    m_state->discordCore->ActivityManager().OnActivityJoinRequest.Disconnect(
        std::exchange(m_discordOnActivityRequestToken, -1));
    m_state->discordCore->LobbyManager().OnNetworkMessage.Disconnect(
        std::exchange(m_discordOnReceiveMessage, -1));
    m_state->discordCore->LobbyManager().OnMemberConnect.Disconnect(
        std::exchange(m_discordOnLobbyMemberConnect, -1));
    m_state->discordCore->LobbyManager().OnMemberUpdate.Disconnect(
        std::exchange(m_discordOnLobbyMemberUpdate, -1));
    m_state->discordCore->LobbyManager().OnMemberDisconnect.Disconnect(
        std::exchange(m_discordOnLobbyMemberDisconnect, -1));
}
#endif

std::expected<void, StarException> PcP2PNetworkingService::setJoinUnavailable() {
    return setJoinLocation(JoinUnavailable());
}

std::expected<void, StarException> PcP2PNetworkingService::setJoinLocal(std::uint32_t capacity) {
    return setJoinLocation(JoinLocal{capacity});
}

std::expected<void, StarException>
PcP2PNetworkingService::setJoinRemote(HostAddressWithPort location) {
    return setJoinLocation(std::move(location));
}

std::expected<void, StarException> Star::PcP2PNetworkingService::setActivityData(
    [[maybe_unused]] std::string_view title, [[maybe_unused]] std::string_view details,
    [[maybe_unused]] std::int64_t startTime,
    [[maybe_unused]] std::optional<std::pair<std::uint16_t, std::uint16_t>> party) {
#ifdef STAR_ENABLE_DISCORD_INTEGRATION
    std::lock_guard discordLocker(m_state->discordMutex);
#endif
    std::lock_guard serviceLocker(m_mutex);

#ifdef STAR_ENABLE_STEAM_INTEGRATION
    if (m_state->steamAvailable) {
        constexpr std::size_t maxBytes = k_cchMaxRichPresenceValueLength - 1;
        auto text = details.empty() ? title : details;
        auto prefix = text.substr(0, maxBytes);
        if ((prefix != m_steamStatusText || party != m_steamStatusPlayers) &&
            (m_steamStatusRetryAfter == std::chrono::steady_clock::time_point{} ||
             std::chrono::steady_clock::now() >= m_steamStatusRetryAfter)) {
            // Reserve the actual player-count suffix before truncating the UTF-8 text.
            char suffix[sizeof(" (65535/65535)")];
            auto end =
                party ? std::format_to(suffix, " ({}/{})", party->first, party->second) : suffix;
            auto suffixSize = static_cast<std::size_t>(end - suffix);
            auto size = std::min(prefix.size(), maxBytes - suffixSize);
            while (size && size < text.size() &&
                   (static_cast<unsigned char>(text[size]) & 0xc0) == 0x80)
                --size;
            char status[k_cchMaxRichPresenceValueLength];
            std::transform(text.begin(), text.begin() + size, status,
                           [](char c) { return static_cast<unsigned char>(c) < 0x20 ? ' ' : c; });
            *std::copy(suffix, end, status + size) = '\0';
            if (SteamAPI_ISteamFriends_SetRichPresence(SteamAPI_SteamFriends(), "status", status)) {
                m_steamStatusText.assign(prefix);
                m_steamStatusPlayers = party;
                m_steamStatusRetryAfter = {};
            } else {
                m_steamStatusRetryAfter =
                    std::chrono::steady_clock::now() + std::chrono::seconds(30);
                if (auto logged = m_state->logger.warn("Steam rejected the game info status");
                    !logged)
                    return std::unexpected(std::move(logged.error()));
            }
        }
    }
#endif

#ifdef STAR_ENABLE_DISCORD_INTEGRATION
    // Presence-only RPC clients can accept activities without exposing a user.
    if (m_state->discordAvailable) {
        if (m_discordUpdatingActivity)
            return {};

        std::optional<discord::UserId> joinUser;
        if (std::holds_alternative<JoinLocal>(m_joinLocation) && m_discordServerLobby &&
            !m_discordServerLobby->secret.empty() && m_state->discordCurrentUser &&
            m_discordServerLobby->owner == m_state->discordCurrentUser->GetId())
            joinUser = m_discordServerLobby->owner;

        if (title != std::string_view(m_discordActivityTitle.utf8()) ||
            details != std::string_view(m_discordActivityDetails.utf8()) ||
            startTime != m_discordActivityStartTime || party != m_discordPartySize ||
            joinUser != m_discordActivityJoinUser || m_discordForceUpdateActivity) {

            discord::Activity activity = {};
            activity.SetType(discord::ActivityType::Playing);
            activity.SetName("Asterbound");
            String activityTitle(title);
            String activityDetails(details);
            activity.SetState(activityTitle.utf8().c_str());
            activity.SetDetails(activityDetails.utf8().c_str());
            activity.GetTimestamps().SetStart(startTime);
            if (party) {
                auto& size = activity.GetParty().GetSize();
                size.SetCurrentSize(party->first);
                size.SetMaxSize(party->second);
            }

            if (m_discordServerLobby)
                activity.GetParty().SetId(Star::to_string(m_discordServerLobby->id).c_str());

            if (joinUser) {
                String joinSecret =
                    Star::format("connect:discord_{}_{}_{}", *joinUser, m_discordServerLobby->id,
                                 m_discordServerLobby->secret);
                activity.GetSecrets().SetJoin(joinSecret.utf8().c_str());
            } else if (std::holds_alternative<HostAddressWithPort>(m_joinLocation)) {
                String address = Star::to_string(std::get<HostAddressWithPort>(m_joinLocation));
                String joinSecret = Star::format("connect:address_{}", address);
                activity.GetSecrets().SetJoin(joinSecret.utf8().c_str());

                activity.GetParty().SetId(address.utf8().c_str());
            }

            m_discordForceUpdateActivity = false;
            m_discordPartySize = party;
            m_discordActivityJoinUser = joinUser;
            m_discordActivityTitle = std::move(activityTitle);
            m_discordActivityDetails = std::move(activityDetails);
            m_discordActivityStartTime = startTime;
            m_discordUpdatingActivity = true;
            m_state->discordCore->ActivityManager().UpdateActivity(activity, [lifetime =
                                                                                  m_discordLifetime,
                                                                              &state = *m_state](
                                                                                 discord::Result
                                                                                     res) {
                // Rich Presence is optional; only a failure to report its diagnostic
                // belongs at the platform's checked error boundary.
                if (auto service = lifetime->service) {
                    std::lock_guard serviceLocker(service->get().m_mutex);
                    service->get().m_discordUpdatingActivity = false;
                }
                if (res != discord::Result::Ok) {
                    if (auto logged =
                            state.logger.warn("Failed to set Discord activity (err {})", (int)res);
                        !logged)
                        state.discordError =
                            StarException(Star::
                                              format("Discord activity failure logging failed: {}",
                                                     logged.error().what()),
                                          ExceptionDiagnostic(
                                              ApplicationException::
                                                  format("Failed to set Discord activity (err {})",
                                                         (int)res)));
                }
            });
        }
    }
#endif
    return {};
}

std::variant<std::monostate, P2PNetworkingPeerId, HostAddressWithPort>
PcP2PNetworkingService::pullPendingJoin() {
    std::lock_guard serviceLocker(m_mutex);
    auto join = std::move(m_pendingJoin);
    m_pendingJoin.emplace<0>();
    return join;
}

std::optional<std::pair<String, RpcPromiseKeeper<P2PJoinRequestReply>>>
Star::PcP2PNetworkingService::pullJoinRequest() {
    std::lock_guard serviceLocker(m_mutex);

#ifdef STAR_ENABLE_DISCORD_INTEGRATION
    if (auto request = m_discordJoinRequests.try_take_back()) {
        auto promisePair = RpcPromise<P2PJoinRequestReply>::make_pair();
        m_pendingDiscordJoinRequests.push_back(std::make_pair(request->first, promisePair.first));
        return std::make_pair(request->second, promisePair.second);
    }
#endif

    return {};
}

void PcP2PNetworkingService::setAcceptingP2PConnections(bool acceptingP2PConnections) {
    List<std::unique_ptr<P2PSocket>> rejectedConnections;
    {
        std::lock_guard serviceLocker(m_mutex);
        m_acceptingP2PConnections = acceptingP2PConnections;
        if (!m_acceptingP2PConnections)
            rejectedConnections = std::exchange(m_pendingIncomingConnections, {});
    }
    // Socket destructors acquire SDK/service/socket locks in that order.
}

List<std::unique_ptr<P2PSocket>> PcP2PNetworkingService::acceptP2PConnections() {
    std::lock_guard serviceLocker(m_mutex);
    return std::exchange(m_pendingIncomingConnections, {});
}

std::expected<void, StarException> Star::PcP2PNetworkingService::update() {
#ifdef STAR_ENABLE_DISCORD_INTEGRATION
    std::lock_guard discordLocker(m_state->discordMutex);
#endif
    std::lock_guard serviceLocker(m_mutex);

#ifdef STAR_ENABLE_DISCORD_INTEGRATION
    for (auto it = m_pendingDiscordJoinRequests.begin();
         it != m_pendingDiscordJoinRequests.end();) {
        auto status = it->second.status();
        if (!status)
            return std::unexpected(std::move(status.error()));
        if (*status == RpcPromiseStatus::Pending) {
            ++it;
            continue;
        }
        auto reply = discord::ActivityJoinRequestReply::Ignore;
        if (*status == RpcPromiseStatus::Succeeded) {
            auto result = it->second.result();
            if (!result)
                return std::unexpected(std::move(result.error()));
            switch (**result) {
                case P2PJoinRequestReply::Yes:
                    reply = discord::ActivityJoinRequestReply::Yes;
                    break;
                case P2PJoinRequestReply::No:
                    reply = discord::ActivityJoinRequestReply::No;
                    break;
                case P2PJoinRequestReply::Ignore:
                    reply = discord::ActivityJoinRequestReply::Ignore;
                    break;
            }
        }
        auto user = it->first;
        it = m_pendingDiscordJoinRequests.erase(it);
        m_state->discordCore->ActivityManager()
            .SendRequestReply(user, reply, [&state = *m_state](discord::Result res) {
                if (res != discord::Result::Ok) {
                    if (auto logged =
                            state.logger.warn("Could not deliver Discord join response (err {})",
                                              (int)res);
                        !logged)
                        state.discordError = std::move(logged.error());
                }
            });
    }
#endif
    return {};
}

std::expected<std::unique_ptr<P2PSocket>, StarException>
PcP2PNetworkingService::connectToPeer(P2PNetworkingPeerId peerId) {
#ifdef STAR_ENABLE_DISCORD_INTEGRATION
    std::lock_guard discordLocker(m_state->discordMutex);
#endif
    std::lock_guard serviceLocker(m_mutex);
    auto parsed = parsePeer(peerId.utf8());
    if (!parsed)
        return std::unexpected(std::move(parsed.error()));
#ifdef STAR_ENABLE_STEAM_INTEGRATION
    if (auto id = std::get_if<std::uint64_t>(&*parsed))
        return std::unique_ptr<P2PSocket>(
            createSteamP2PSocket(CSteamID(static_cast<::uint64>(*id))));
#endif

#ifdef STAR_ENABLE_DISCORD_INTEGRATION
    if (auto peer = std::get_if<DiscordPeer>(&*parsed))
        return discordConnectRemote(*peer);
#endif

    return std::unexpected(ApplicationException("Peer transport unavailable"));
}

auto PcP2PNetworkingService::parsePeer([[maybe_unused]] std::string_view target) const
    -> std::expected<PeerTarget, StarException> {
#if defined(STAR_ENABLE_STEAM_INTEGRATION) || defined(STAR_ENABLE_DISCORD_INTEGRATION)
    auto positiveId = [](std::string_view text, auto& id) {
        if (text.empty())
            return false;
        auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), id);
        return ec == std::errc{} && ptr == text.data() + text.size() && id > 0;
    };
#endif
#ifdef STAR_ENABLE_STEAM_INTEGRATION
    if (target.starts_with("steamid_") && m_state->steamAvailable) {
        std::uint64_t id = 0;
        if (!positiveId(target.substr(8), id) || !CSteamID(static_cast<::uint64>(id)).IsValid())
            return std::unexpected(ApplicationException("Invalid Steam friend ID"));
        return PeerTarget{id};
    }
#endif
#ifdef STAR_ENABLE_DISCORD_INTEGRATION
    if (target.starts_with("discord_") && m_state->discordAvailable && m_discordLobbiesAvailable) {
        target.remove_prefix(8);
        DiscordPeer peer{};
        auto takeId = [&](auto& id) {
            auto end = target.find('_');
            if (end == target.npos || !positiveId(target.substr(0, end), id))
                return false;
            target.remove_prefix(end + 1);
            return true;
        };
        if (!takeId(peer.user) || !takeId(peer.lobby) || target.empty() ||
            target.size() >= sizeof(DiscordLobbySecret) || target.find('\0') != target.npos)
            return std::unexpected(ApplicationException("Invalid Discord lobby invitation"));
        peer.secret = target;
        return PeerTarget{peer};
    }
#endif
    return std::unexpected(ApplicationException("Unsupported invitation transport"));
}

std::expected<void, StarException>
PcP2PNetworkingService::addPendingJoin(std::string_view connectionString) {
    constexpr std::string_view prefix = "+platform:";
    if (!connectionString.starts_with(prefix))
        return m_state->logger.warn("Ignoring malformed platform invitation");
    return queueInvitation(connectionString.substr(prefix.size()));
}

std::expected<void, StarException>
PcP2PNetworkingService::queueInvitation(std::string_view command) {
    constexpr std::string_view prefix = "connect:";
    if (!command.starts_with(prefix))
        return m_state->logger.warn("Ignoring unknown platform invitation command");
    auto target = command.substr(prefix.size());
    if (target.starts_with("address_")) {
        auto address = HostAddressWithPort::lookup(String(target.substr(8)));
        if (!address)
            return m_state->logger.warn_exception("Ignoring invalid platform invitation address",
                                                  ExceptionDiagnostic(address.error()));
        std::lock_guard serviceLocker(m_mutex);
        m_pendingJoin = std::move(*address);
    } else {
        std::lock_guard serviceLocker(m_mutex);
        if (auto parsed = parsePeer(target); !parsed)
            return m_state->logger.warn_exception("Ignoring invalid platform invitation",
                                                  ExceptionDiagnostic(parsed.error()));
        m_pendingJoin = P2PNetworkingPeerId(target);
    }
    return {};
}

#ifdef STAR_ENABLE_STEAM_INTEGRATION

PcP2PNetworkingService::SteamP2PSocket::~SteamP2PSocket() {
    std::lock_guard serviceLocker(parent.get().m_mutex);
    std::lock_guard socketLocker(mutex);
    parent.get().steamCloseSocket(*this);
}

bool PcP2PNetworkingService::SteamP2PSocket::isOpen() {
    std::lock_guard socketLocker(mutex);
    return connected;
}

std::expected<bool, StarException>
PcP2PNetworkingService::SteamP2PSocket::sendMessage(ByteArray const& message) {
    std::lock_guard socketLocker(mutex);
    if (error)
        return std::unexpected(*error);
    if (!connected)
        return false;

    if (!SteamAPI_ISteamNetworking_SendP2PPacket(SteamAPI_SteamNetworking(),
                                                 steamId.ConvertToUint64(), message.span().data(),
                                                 message.size(), k_EP2PSendReliable, 0))
        return std::unexpected(
            ApplicationException("SteamNetworking::SendP2PPacket unexpectedly returned false"));
    return true;
}

std::expected<std::optional<ByteArray>, StarException>
PcP2PNetworkingService::SteamP2PSocket::receiveMessage() {
    std::unique_lock socketLocker(mutex);
    if (error)
        return std::unexpected(*error);
    if (!incoming.empty()) {
        auto message = incoming.take_front();
        if (!message)
            return std::unexpected(std::move(message.error()));
        return std::optional<ByteArray>(std::move(*message));
    }

    if (connected) {
        socketLocker.unlock();
        {
            std::lock_guard serviceLocker(parent.get().m_mutex);
            auto received = parent.get().steamReceiveAll();
            if (!received)
                return std::unexpected(std::move(received.error()));
        }

        socketLocker.lock();
        if (!incoming.empty()) {
            auto message = incoming.take_front();
            if (!message)
                return std::unexpected(std::move(message.error()));
            return std::optional<ByteArray>(std::move(*message));
        }
    }

    return {};
}

auto PcP2PNetworkingService::createSteamP2PSocket(CSteamID steamId)
    -> std::unique_ptr<SteamP2PSocket> {
    if (auto oldSocket = m_steamOpenSockets.find_ref(steamId.ConvertToUint64())) {
        std::lock_guard socketLocker(oldSocket->get().get().mutex);
        steamCloseSocket(oldSocket->get().get());
    }

    auto socket = std::make_unique<SteamP2PSocket>(*this);
    socket->steamId = steamId;
    socket->connected = true;

    m_steamOpenSockets.insert_or_assign(steamId.ConvertToUint64(), std::ref(*socket));

    return socket;
}

std::expected<void, StarException>
PcP2PNetworkingService::steamOnConnectionFailure(P2PSessionConnectFail_t& callback) {
    std::lock_guard serviceLocker(m_mutex);
    auto logged = m_state->logger.warn("Connection with Steam user {} failed (error code: {})",
                                       callback.m_steamIDRemote.ConvertToUint64(),
                                       callback.m_eP2PSessionError);
    if (auto socket = m_steamOpenSockets.find_ref(callback.m_steamIDRemote.ConvertToUint64())) {
        std::lock_guard socketLocker(socket->get().get().mutex);
        socket->get().get().error =
            ApplicationException::format("Connection with Steam user {} failed (error code: {})",
                                         callback.m_steamIDRemote.ConvertToUint64(),
                                         callback.m_eP2PSessionError);
        steamCloseSocket(socket->get().get());
    }
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    return {};
}

std::expected<void, StarException>
PcP2PNetworkingService::steamOnJoinRequested(GameRichPresenceJoinRequested_t& callback) {
    return addPendingJoin(callback.m_rgchConnect);
}

std::expected<void, StarException>
PcP2PNetworkingService::steamOnSessionRequest(P2PSessionRequest_t& callback) {
    std::lock_guard serviceLocker(m_mutex);
    // Not sure whether this HasFriend call is actually necessary, or whether
    // non-friends can even initiate P2P sessions.
    if (m_acceptingP2PConnections &&
        SteamAPI_ISteamFriends_HasFriend(SteamAPI_SteamFriends(),
                                         callback.m_steamIDRemote.ConvertToUint64(),
                                         k_EFriendFlagImmediate)) {
        if (SteamAPI_ISteamNetworking_AcceptP2PSessionWithUser(SteamAPI_SteamNetworking(),
                                                               callback.m_steamIDRemote
                                                                   .ConvertToUint64())) {
            m_pendingIncomingConnections.push_back(createSteamP2PSocket(callback.m_steamIDRemote));
            return m_state->logger.info("Accepted Steam P2P connection with user {}",
                                        callback.m_steamIDRemote.ConvertToUint64());
        } else {
            return m_state->logger.error("Accepting Steam P2P connection from user {} failed!",
                                         callback.m_steamIDRemote.ConvertToUint64());
        }
    } else {
        return m_state->logger.error("Ignoring Steam P2P connection from user {}",
                                     callback.m_steamIDRemote.ConvertToUint64());
    }
    return {};
}

void PcP2PNetworkingService::steamCloseSocket(SteamP2PSocket& socket) {
    if (socket.connected) {
        auto logged = m_state->logger.info("Closing P2P connection with Steam user {}",
                                           socket.steamId.ConvertToUint64());
        if (!logged)
            EmergencyLog::error("Could not log Steam socket cleanup: {}", logged.error().what());
        m_steamOpenSockets.remove(socket.steamId.ConvertToUint64());
        socket.connected = false;
    }
    SteamAPI_ISteamNetworking_CloseP2PSessionWithUser(SteamAPI_SteamNetworking(),
                                                      socket.steamId.ConvertToUint64());
}

std::expected<void, StarException> PcP2PNetworkingService::steamReceiveAll() {
    std::uint32_t messageSize;
    CSteamID messageRemoteUser;
    while (SteamAPI_ISteamNetworking_IsP2PPacketAvailable(SteamAPI_SteamNetworking(), &messageSize,
                                                          0)) {
        ByteArray data(messageSize, 0);
        if (!SteamAPI_ISteamNetworking_ReadP2PPacket(SteamAPI_SteamNetworking(), data.span().data(),
                                                     messageSize, &messageSize, &messageRemoteUser,
                                                     0))
            return std::unexpected(
                ApplicationException("SteamNetworking::ReadP2PPacket returned false"));
        data.resize(messageSize);
        if (auto openSocket = m_steamOpenSockets.find_ref(messageRemoteUser.ConvertToUint64())) {
            std::lock_guard socketLocker(openSocket->get().get().mutex);
            openSocket->get().get().incoming.push_back(std::move(data));
        }
    }
    return {};
}

#endif

#ifdef STAR_ENABLE_DISCORD_INTEGRATION

PcP2PNetworkingService::DiscordP2PSocket::~DiscordP2PSocket() {
    std::lock_guard discordLocker(state->discordMutex);
    if (auto service = lifetime->service) {
        std::lock_guard serviceLocker(service->get().m_mutex);
        std::lock_guard socketLocker(mutex);
        service->get().discordCloseSocket(*this);
    }
}

bool PcP2PNetworkingService::DiscordP2PSocket::isOpen() {
    std::lock_guard socketLocker(mutex);
    return mode != DiscordSocketMode::Disconnected;
}

std::expected<bool, StarException>
PcP2PNetworkingService::DiscordP2PSocket::sendMessage(ByteArray const& message) {
    std::lock_guard discordLocker(state->discordMutex);
    std::lock_guard socketLocker(mutex);
    if (error)
        return std::unexpected(*error);
    if (!lifetime->service || mode != DiscordSocketMode::Connected)
        return false;

    discord::Result res =
        state->discordCore->LobbyManager().SendNetworkMessage(lobbyId, remoteUserId,
                                                              DiscordMainNetworkChannel,
                                                              (std::uint8_t*)message.span().data(),
                                                              message.size());
    if (res != discord::Result::Ok)
        return std::unexpected(
            ApplicationException::format("discord::Network::Send returned error (err {})",
                                         (int)res));

    return true;
}

std::expected<std::optional<ByteArray>, StarException>
PcP2PNetworkingService::DiscordP2PSocket::receiveMessage() {
    std::lock_guard socketLocker(mutex);
    if (error)
        return std::unexpected(*error);
    if (!incoming.empty()) {
        auto message = incoming.take_front();
        if (!message)
            return std::unexpected(std::move(message.error()));
        return std::optional<ByteArray>(std::move(*message));
    }
    return {};
}

void PcP2PNetworkingService::discordReleaseLobby() {
    auto lobby = std::move(*m_discordServerLobby);
    m_discordServerLobby.reset();
    m_discordForceUpdateActivity = true;
    auto res = m_state->discordCore->LobbyManager().DisconnectNetwork(lobby.id);
    if (res != discord::Result::Ok)
        recordDiscordCallbackError(*m_state,
                                   ApplicationException::format("Could not disconnect Discord "
                                                                "lobby network {} (err {})",
                                                                lobby.id, (int)res));
    if (lobby.secret.empty())
        disconnectDiscordLobby(*m_state, lobby.id);
    else
        deleteDiscordLobby(*m_state, lobby.id);
}

void PcP2PNetworkingService::discordCloseSocket(DiscordP2PSocket& socket) {
    if (socket.mode != DiscordSocketMode::Disconnected) {
        m_discordOpenSockets.remove(socket.remoteUserId);

        if (socket.mode == DiscordSocketMode::Connected && m_discordOpenSockets.empty() &&
            m_discordServerLobby && m_discordServerLobby->id == socket.lobbyId &&
            (m_discordServerLobby->secret.empty() ||
             !std::holds_alternative<JoinLocal>(m_joinLocation)))
            discordReleaseLobby();

        socket.mode = DiscordSocketMode::Disconnected;
    }
}

std::expected<std::unique_ptr<P2PSocket>, StarException>
PcP2PNetworkingService::discordConnectRemote(DiscordPeer const& peer) {
    auto remoteUserId = peer.user;
    auto lobbyId = peer.lobby;
    if (auto logged = m_state->logger.info("Connecting to Discord lobby {}", lobbyId); !logged)
        return std::unexpected(std::move(logged.error()));
    if (auto oldSocket = m_discordOpenSockets.find_ref(remoteUserId)) {
        std::lock_guard socketLocker(oldSocket->get().get().mutex);
        discordCloseSocket(oldSocket->get().get());
    }

    std::unique_ptr<DiscordP2PSocket> socket(new DiscordP2PSocket);
    socket->state = m_state;
    socket->lifetime = m_discordLifetime;
    socket->connectionGeneration = ++m_discordConnectionGeneration;
    socket->mode = DiscordSocketMode::Startup;
    socket->remoteUserId = remoteUserId;
    socket->lobbyId = lobbyId;
    m_discordOpenSockets.insert_or_assign(remoteUserId, std::ref(*socket));

    m_state->discordCore->LobbyManager()
        .ConnectLobby(lobbyId, peer.secret.data(),
                      [lifetime = m_discordLifetime, &state = *m_state, remoteUserId, lobbyId,
                       generation = socket->connectionGeneration](discord::Result res,
                                                                  discord::Lobby const&) {
                          auto service = lifetime->service;
                          if (!service) {
                              if (res == discord::Result::Ok)
                                  disconnectDiscordLobby(state, lobbyId);
                              return;
                          }
                          std::lock_guard serviceLocker(service->get().m_mutex);
                          auto socketRef =
                              service->get().m_discordOpenSockets.find_ref(remoteUserId);
                          if (!socketRef ||
                              socketRef->get().get().connectionGeneration != generation) {
                              if (res == discord::Result::Ok) {
                                  // A replacement connection to this lobby owns the shared membership.
                                  bool inUse = service->get().m_discordServerLobby &&
                                               service->get().m_discordServerLobby->id == lobbyId;
                                  for (auto const& entry : service->get().m_discordOpenSockets)
                                      inUse = inUse || entry.second.get().lobbyId == lobbyId;
                                  if (!inUse)
                                      disconnectDiscordLobby(state, lobbyId);
                              }
                              return;
                          }
                          auto& socket = socketRef->get().get();
                          std::lock_guard socketLocker(socket.mutex);
                          if (res != discord::Result::Ok) {
                              socket.error = ApplicationException::
                                  format("Discord lobby {} connection failed (err {})", lobbyId,
                                         (int)res);
                              service->get().discordCloseSocket(socket);
                              return;
                          }
                          res = state.discordCore->LobbyManager().ConnectNetwork(lobbyId);
                          if (res != discord::Result::Ok) {
                              socket.error = ApplicationException::
                                  format("Discord lobby {} network connection failed (err {})",
                                         lobbyId, (int)res);
                              service->get().discordCloseSocket(socket);
                              disconnectDiscordLobby(state, lobbyId);
                              return;
                          }
                          res = state.discordCore->LobbyManager()
                                    .OpenNetworkChannel(lobbyId, DiscordMainNetworkChannel, true);
                          if (res != discord::Result::Ok) {
                              socket.error = ApplicationException::
                                  format("Discord lobby {} channel opening failed (err {})",
                                         lobbyId, (int)res);
                              auto disconnectResult =
                                  state.discordCore->LobbyManager().DisconnectNetwork(lobbyId);
                              if (disconnectResult != discord::Result::Ok)
                                  recordDiscordCallbackError(state,
                                                             ApplicationException::
                                                                 format("Could not disconnect "
                                                                        "Discord lobby network {} "
                                                                        "(err {})",
                                                                        lobbyId,
                                                                        (int)disconnectResult));
                              service->get().discordCloseSocket(socket);
                              disconnectDiscordLobby(state, lobbyId);
                              return;
                          }
                          socket.mode = DiscordSocketMode::Connected;
                          if (auto logged = state.logger.info("Discord P2P connection opened to "
                                                              "remote user {} via lobby {}",
                                                              remoteUserId, lobbyId);
                              !logged)
                              state.discordError = std::move(logged.error());
                          service->get().m_discordServerLobby = DiscordLobby{lobbyId, {}, {}};
                          service->get().m_discordForceUpdateActivity = true;
                      });

    return std::unique_ptr<P2PSocket>(std::move(socket));
}

void PcP2PNetworkingService::discordOnReceiveMessage(discord::LobbyId lobbyId,
                                                     discord::UserId userId,
                                                     discord::NetworkChannelId channel,
                                                     std::span<std::uint8_t const> data) {
    std::lock_guard serviceLocker(m_mutex);

    if (!m_discordServerLobby || lobbyId != m_discordServerLobby->id) {
        recordDiscordCallbackError(*m_state, ApplicationException::
                                                 format("Received message from unexpected lobby {}",
                                                        lobbyId));
        return;
    }

    if (auto socket = m_discordOpenSockets.find_ref(userId)) {
        if (channel == DiscordMainNetworkChannel) {
            std::lock_guard socketLocker(socket->get().get().mutex);
            socket->get().get().incoming.push_back(
                ByteArray(std::span(reinterpret_cast<char const*>(data.data()), data.size())));
        } else {
            recordDiscordCallbackError(*m_state, ApplicationException::
                                                     format("Received Discord message on "
                                                            "unexpected channel {}, ignoring",
                                                            channel));
        }
    }
}

void PcP2PNetworkingService::discordOnLobbyMemberConnect(discord::LobbyId lobbyId,
                                                         discord::UserId userId) {
    std::lock_guard serviceLocker(m_mutex);
    // Admission policy does not invalidate established sockets.
    if (m_acceptingP2PConnections && m_discordServerLobby && m_discordServerLobby->id == lobbyId &&
        !m_discordServerLobby->secret.empty() && m_state->discordCurrentUser &&
        m_discordServerLobby->owner == m_state->discordCurrentUser->GetId() &&
        userId != m_discordServerLobby->owner) {
        if (!m_discordOpenSockets.contains(userId)) {
            std::unique_ptr<DiscordP2PSocket> socket(new DiscordP2PSocket);
            socket->state = m_state;
            socket->lifetime = m_discordLifetime;
            socket->lobbyId = lobbyId;
            socket->remoteUserId = userId;
            socket->mode = DiscordSocketMode::Connected;

            m_discordOpenSockets.insert_or_assign(userId, std::ref(*socket));
            m_pendingIncomingConnections.push_back(std::move(socket));
            if (auto logged =
                    m_state->logger.info("Accepted new Discord connection from remote user {}",
                                         userId);
                !logged)
                m_state->discordError = std::move(logged.error());
        }
    }
}

void PcP2PNetworkingService::discordOnLobbyMemberUpdate(discord::LobbyId lobbyId,
                                                        discord::UserId userId) {
    discordOnLobbyMemberConnect(lobbyId, userId);
}

void PcP2PNetworkingService::discordOnLobbyMemberDisconnect(discord::LobbyId lobbyId,
                                                            discord::UserId userId) {
    std::lock_guard serviceLocker(m_mutex);
    if (m_discordServerLobby && m_discordServerLobby->id == lobbyId) {
        if (auto socket = m_discordOpenSockets.find_ref(userId)) {
            std::lock_guard socketLocker(socket->get().get().mutex);
            discordCloseSocket(socket->get().get());
        }
    }
}

#endif

std::expected<void, StarException> PcP2PNetworkingService::setJoinLocation(JoinLocation location) {
#ifdef STAR_ENABLE_DISCORD_INTEGRATION
    std::lock_guard discordLocker(m_state->discordMutex);
#endif
    std::lock_guard serviceLocker(m_mutex);

    bool changed = location != m_joinLocation;
#ifdef STAR_ENABLE_DISCORD_INTEGRATION
    bool retainLobby = m_discordServerLobby && !m_discordOpenSockets.empty();
    bool canHost = m_state->discordAvailable && m_state->discordCurrentUser &&
                   m_discordLobbiesAvailable && !retainLobby;
    bool replaceOwner = canHost && m_discordServerLobby && !m_discordServerLobby->secret.empty() &&
                        m_discordServerLobby->owner != m_state->discordCurrentUser->GetId();
    if (!changed && !(std::holds_alternative<JoinLocal>(location) && canHost &&
                      (m_discordHostDeferred || replaceOwner)))
        return {};
#else
    if (!changed)
        return {};
#endif
#ifdef STAR_ENABLE_DISCORD_INTEGRATION
    std::optional<discord::LobbyTransaction> createLobby;
    if (canHost && std::holds_alternative<JoinLocal>(location)) {
        createLobby.emplace();
        auto result = m_state->discordCore->LobbyManager().GetLobbyCreateTransaction(&*createLobby);
        if (result != discord::Result::Ok)
            return std::unexpected(
                ApplicationException::
                    format("discord::Lobbies::CreateLobbyTransaction failed (err {})",
                           (int)result));
        result = createLobby->SetCapacity(std::get<JoinLocal>(location).capacity);
        if (result != discord::Result::Ok)
            return std::unexpected(
                ApplicationException::format("Discord lobby capacity was rejected (err {})",
                                             (int)result));
        result = createLobby->SetType(discord::LobbyType::Private);
        if (result != discord::Result::Ok)
            return std::unexpected(
                ApplicationException::format("Discord lobby type was rejected (err {})",
                                             (int)result));
    }
#endif

#ifdef STAR_ENABLE_STEAM_INTEGRATION
    if (changed && m_state->steamAvailable) {
        if (std::holds_alternative<JoinUnavailable>(location)) {
            if (auto logged = m_state->logger.info("Clearing Steam rich presence connection");
                !logged)
                return std::unexpected(std::move(logged.error()));
            if (!SteamAPI_ISteamFriends_SetRichPresence(SteamAPI_SteamFriends(), "connect", ""))
                return std::unexpected(
                    ApplicationException("Steam rejected clearing rich presence"));

        } else if (std::holds_alternative<JoinLocal>(location)) {
            auto steamId = SteamAPI_ISteamUser_GetSteamID(SteamAPI_SteamUser());
            if (auto logged =
                    m_state->logger.info("Setting Steam rich presence connection as steamid_{}",
                                         steamId);
                !logged)
                return std::unexpected(std::move(logged.error()));
            if (!SteamAPI_ISteamFriends_SetRichPresence(SteamAPI_SteamFriends(), "connect",
                                                        Star::format("+platform:connect:steamid_{}",
                                                                     steamId)
                                                            .c_str()))
                return std::unexpected(ApplicationException("Steam rejected local rich presence"));

        } else if (std::holds_alternative<HostAddressWithPort>(location)) {
            auto const& address = std::get<HostAddressWithPort>(location);
            if (auto logged =
                    m_state->logger.info("Setting Steam rich presence connection as address_{}",
                                         address);
                !logged)
                return std::unexpected(std::move(logged.error()));
            if (!SteamAPI_ISteamFriends_SetRichPresence(SteamAPI_SteamFriends(), "connect",
                                                        Star::format("+platform:connect:address_{}",
                                                                     address)
                                                            .c_str()))
                return std::unexpected(ApplicationException("Steam rejected remote rich presence"));
        }
    }
#endif
    m_joinLocation = location;

#ifdef STAR_ENABLE_DISCORD_INTEGRATION
    ++m_discordLobbyGeneration;
    m_discordForceUpdateActivity = true;
    if (m_state->discordAvailable && m_discordLobbiesAvailable) {
        m_discordHostDeferred = std::holds_alternative<JoinLocal>(location) && !createLobby;
        if (m_discordServerLobby && !retainLobby)
            discordReleaseLobby();

        if (createLobby) {
            m_state->discordCore->LobbyManager()
                .CreateLobby(*createLobby, [lifetime = m_discordLifetime, &state = *m_state,
                                            generation =
                                                m_discordLobbyGeneration](discord::Result res,
                                                                          discord::Lobby const&
                                                                              lobby) {
                    auto service = lifetime->service;
                    if (!service) {
                        if (res == discord::Result::Ok)
                            deleteDiscordLobby(state, lobby.GetId());
                        return;
                    }
                    std::lock_guard serviceLocker(service->get().m_mutex);
                    if (generation != service->get().m_discordLobbyGeneration) {
                        if (res == discord::Result::Ok)
                            deleteDiscordLobby(state, lobby.GetId());
                        return;
                    }
                    if (res == discord::Result::InvalidCommand) {
                        service->get().m_discordLobbiesAvailable = false;
                        service->get().m_discordForceUpdateActivity = true;
                        if (auto logged = state.logger.warn(
                                "Discord client does not support lobby networking; disabling "
                                "Discord lobbies for this session (Rich Presence and other "
                                "networking remain available)");
                            !logged)
                            state.discordError = std::move(logged.error());
                        return;
                    }
                    if (res != discord::Result::Ok) {
                        recordDiscordCallbackError(state, ApplicationException::
                                                              format("Failed to create Discord "
                                                                     "lobby (err {})",
                                                                     (int)res));
                        return;
                    }
                    auto lobbyId = lobby.GetId();
                    res = state.discordCore->LobbyManager().ConnectNetwork(lobbyId);
                    if (res == discord::Result::Ok) {
                        res = state.discordCore->LobbyManager()
                                  .OpenNetworkChannel(lobbyId, DiscordMainNetworkChannel, true);
                        if (res == discord::Result::Ok) {
                            service->get().m_discordServerLobby =
                                DiscordLobby{lobbyId, String(std::string_view(lobby.GetSecret())),
                                             lobby.GetOwnerId()};
                            service->get().m_discordForceUpdateActivity = true;
                            return;
                        }
                        recordDiscordCallbackError(state, ApplicationException::
                                                              format("Failed to open Discord main "
                                                                     "network channel (err {})",
                                                                     (int)res));
                        auto disconnectResult =
                            state.discordCore->LobbyManager().DisconnectNetwork(lobbyId);
                        if (disconnectResult != discord::Result::Ok)
                            recordDiscordCallbackError(state,
                                                       ApplicationException::
                                                           format("Could not disconnect Discord "
                                                                  "lobby network {} (err {})",
                                                                  lobbyId, (int)disconnectResult));
                    } else {
                        recordDiscordCallbackError(state, ApplicationException::
                                                              format("Failed to join Discord lobby "
                                                                     "network (err {})",
                                                                     (int)res));
                    }
                    deleteDiscordLobby(state, lobbyId);
                });
        }
    }
#endif
    return {};
}

}  // namespace Star
