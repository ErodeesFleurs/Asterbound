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

#if defined(STAR_ENABLE_STEAM_INTEGRATION) || defined(STAR_ENABLE_DISCORD_INTEGRATION)
static std::optional<ByteArray> pop_message(Deque<ByteArray>& incoming) {
    if (incoming.empty())
        return {};
    auto message = std::move(incoming.front());
    incoming.pop_front();
    return message;
}
#endif

#ifdef STAR_ENABLE_DISCORD_INTEGRATION

discord::NetworkChannelId const DISCORD_MAIN_NETWORK_CHANNEL = 0;

// SDK callbacks cannot return diagnostics; the owning state carries their errors
// to the application's checked update boundary.
static void record_discord_callback_error(PcPlatformServicesState& state, StarException error) {
    auto logged = state.logger.error("{}", error.what());
    if (!logged)
        error = StarException(Star::format("Discord callback logging failed: {}",
                                           logged.error().what()),
                              ExceptionDiagnostic(error));
    state.publish_discord_error(std::move(error));
}

static void delete_discord_lobby(PcPlatformServicesState& state, discord::LobbyId lobbyId) {
    state.discordCore->LobbyManager().DeleteLobby(lobbyId, [lobbyId, &state](discord::Result res) {
        if (res != discord::Result::Ok && !state.discord_stopped(res))
            record_discord_callback_error(state,
                                          ApplicationException::
                                              format("Could not delete Discord lobby {} (err {})",
                                                     lobbyId, (int)res));
    });
}

static void disconnect_discord_lobby(PcPlatformServicesState& state, discord::LobbyId lobbyId) {
    state.discordCore->LobbyManager().DisconnectLobby(lobbyId, [lobbyId,
                                                                &state](discord::Result res) {
        if (res != discord::Result::Ok && !state.discord_stopped(res))
            record_discord_callback_error(state,
                                          ApplicationException::
                                              format("Could not leave Discord lobby {} (err {})",
                                                     lobbyId, (int)res));
    });
}

#endif

PcP2PNetworkingService::PcP2PNetworkingService(std::shared_ptr<PcPlatformServicesState> state)
    : state_(std::move(state))
#ifdef STAR_ENABLE_STEAM_INTEGRATION
      ,
      callbackConnectionFailure_(state_->steamDispatch, *this,
                                 &PcP2PNetworkingService::steam_on_connection_failure_),
      callbackJoinRequested_(state_->steamDispatch, *this,
                             &PcP2PNetworkingService::steam_on_join_requested_),
      callbackSessionRequest_(state_->steamDispatch, *this,
                              &PcP2PNetworkingService::steam_on_session_request_)
#endif
{

#ifdef STAR_ENABLE_DISCORD_INTEGRATION
    std::lock_guard discordLocker(state_->discordMutex);
    if (state_->discordAvailable) {
        discordLobbiesAvailable_ = true;
        discordLifetime_->service = std::ref(*this);
        state_->discordDisconnected = [this] {
            std::lock_guard serviceLocker(mutex_);
            discord_detach_();
        };

        discordPartySize_ = {};

        discordOnActivityJoinToken_ = state_->discordCore->ActivityManager().OnActivityJoin.Connect(
            [&service = *this](char const* peerId) {
                if (auto joined = service.queue_invitation_(peerId); !joined)
                    service.state_->publish_discord_error(std::move(joined.error()));
            });
        discordOnActivityRequestToken_ =
            state_->discordCore->ActivityManager().OnActivityJoinRequest.Connect(
                [&service = *this](discord::User const& user) {
                    std::lock_guard serviceLocker(service.mutex_);
                    String userName(std::string_view(user.GetUsername()));
                    if (auto logged =
                            service.state_->logger.info("Received join request from user '{}'",
                                                        userName);
                        !logged) {
                        service.state_->publish_discord_error(std::move(logged.error()));
                        return;
                    }
                    service.discordJoinRequests_.emplace_back(user.GetId(), std::move(userName));
                });
        discordOnReceiveMessage_ = state_->discordCore->LobbyManager().OnNetworkMessage.Connect(
            [&service = *this](discord::LobbyId lobby, discord::UserId user,
                               discord::NetworkChannelId channel, std::uint8_t* data,
                               std::uint32_t size) {
                service.discord_on_receive_message_(lobby, user, channel, {data, size});
            });
        discordOnLobbyMemberConnect_ = state_->discordCore->LobbyManager().OnMemberConnect.Connect(
            [&service = *this](discord::LobbyId lobby, discord::UserId user) {
                service.discord_on_lobby_member_connect_(lobby, user);
            });
        discordOnLobbyMemberUpdate_ = state_->discordCore->LobbyManager().OnMemberUpdate.Connect(
            [&service = *this](discord::LobbyId lobby, discord::UserId user) {
                service.discord_on_lobby_member_update_(lobby, user);
            });
        discordOnLobbyMemberDisconnect_ =
            state_->discordCore->LobbyManager().OnMemberDisconnect.Connect(
                [&service = *this](discord::LobbyId lobby, discord::UserId user) {
                    service.discord_on_lobby_member_disconnect_(lobby, user);
                });
    }
#endif
}

PcP2PNetworkingService::~PcP2PNetworkingService() {
#ifdef STAR_ENABLE_DISCORD_INTEGRATION
    std::lock_guard discordLocker(state_->discordMutex);
    state_->discordDisconnected = {};
    if (discordLifetime_->service)
        discord_detach_();
#endif
}

#ifdef STAR_ENABLE_DISCORD_INTEGRATION
void PcP2PNetworkingService::discord_detach_() {
    discordLifetime_->service.reset();
    discordLobbiesAvailable_ = false;
    discordJoinRequests_.clear();
    if (pendingJoin_) {
        auto peer = std::get_if<P2PNetworkingPeerId>(&*pendingJoin_);
        if (peer && std::string_view(peer->utf8()).starts_with("discord_"))
            pendingJoin_.reset();
    }
    for (auto const& entry : discordOpenSockets_) {
        auto& socket = entry.second.get();
        auto pending = std::ranges::find(pendingIncomingConnections_, &socket,
                                         &std::unique_ptr<P2PSocket>::get);
        if (pending != pendingIncomingConnections_.end()) {
            // Not yet published: disarm the destructor before erasing under discordMutex.
            socket.lifetime.reset();
            pendingIncomingConnections_.erase(pending);
        } else {
            std::lock_guard socketLocker(socket.mutex);
            socket.mode = DiscordSocketMode::Disconnected;
        }
    }
    discordOpenSockets_.clear();
    if (discordServerLobby_)
        discord_release_lobby_();

    state_->discordCore->ActivityManager().OnActivityJoin.Disconnect(
        std::exchange(discordOnActivityJoinToken_, -1));
    state_->discordCore->ActivityManager().OnActivityJoinRequest.Disconnect(
        std::exchange(discordOnActivityRequestToken_, -1));
    state_->discordCore->LobbyManager().OnNetworkMessage.Disconnect(
        std::exchange(discordOnReceiveMessage_, -1));
    state_->discordCore->LobbyManager().OnMemberConnect.Disconnect(
        std::exchange(discordOnLobbyMemberConnect_, -1));
    state_->discordCore->LobbyManager().OnMemberUpdate.Disconnect(
        std::exchange(discordOnLobbyMemberUpdate_, -1));
    state_->discordCore->LobbyManager().OnMemberDisconnect.Disconnect(
        std::exchange(discordOnLobbyMemberDisconnect_, -1));
}
#endif

std::expected<void, StarException>
PcP2PNetworkingService::set_join_policy(bool accepting, JoinTarget const& target) {
    set_accepting_p2_p_connections_(accepting);
    return set_join_location_(target);
}

std::expected<void, StarException> PcP2PNetworkingService::withdraw_join_policy() {
    auto result = set_join_location_(JoinUnavailable{});
    set_accepting_p2_p_connections_(false);
    return result;
}

std::expected<void, StarException> Star::PcP2PNetworkingService::set_activity_data(
    [[maybe_unused]] std::string_view title, [[maybe_unused]] std::string_view details,
    [[maybe_unused]] std::int64_t startTime,
    [[maybe_unused]] std::optional<std::pair<std::uint16_t, std::uint16_t>> party) {
#ifdef STAR_ENABLE_DISCORD_INTEGRATION
    std::lock_guard discordLocker(state_->discordMutex);
#endif
    std::lock_guard serviceLocker(mutex_);

#ifdef STAR_ENABLE_STEAM_INTEGRATION
    if (state_->steamAvailable) {
        constexpr std::size_t MAX_BYTES = k_cchMaxRichPresenceValueLength - 1;
        auto text = details.empty() ? title : details;
        auto prefix = text.substr(0, MAX_BYTES);
        if ((prefix != steamStatusText_ || party != steamStatusPlayers_) &&
            (steamStatusRetryAfter_ == std::chrono::steady_clock::time_point{} ||
             std::chrono::steady_clock::now() >= steamStatusRetryAfter_)) {
            // Reserve the actual player-count suffix before truncating the UTF-8 text.
            char suffix[sizeof(" (65535/65535)")];
            auto end =
                party ? std::format_to(suffix, " ({}/{})", party->first, party->second) : suffix;
            auto suffixSize = static_cast<std::size_t>(end - suffix);
            auto size = std::min(prefix.size(), MAX_BYTES - suffixSize);
            while (size && size < text.size() &&
                   (static_cast<unsigned char>(text[size]) & 0xc0) == 0x80)
                --size;
            char status[k_cchMaxRichPresenceValueLength];
            std::transform(text.begin(), text.begin() + size, status,
                           [](char c) { return static_cast<unsigned char>(c) < 0x20 ? ' ' : c; });
            *std::copy(suffix, end, status + size) = '\0';
            if (SteamAPI_ISteamFriends_SetRichPresence(SteamAPI_SteamFriends(), "status", status)) {
                steamStatusText_.assign(prefix);
                steamStatusPlayers_ = party;
                steamStatusRetryAfter_ = {};
            } else {
                steamStatusRetryAfter_ =
                    std::chrono::steady_clock::now() + std::chrono::seconds(30);
                if (auto logged = state_->logger.warn("Steam rejected the game info status");
                    !logged)
                    return std::unexpected(std::move(logged.error()));
            }
        }
    }
#endif

#ifdef STAR_ENABLE_DISCORD_INTEGRATION
    // Presence-only RPC clients can accept activities without exposing a user.
    if (state_->discordAvailable) {
        if (discordUpdatingActivity_)
            return {};

        std::optional<discord::UserId> joinUser;
        if (std::holds_alternative<JoinLocal>(joinLocation_) && discordServerLobby_ &&
            !discordServerLobby_->secret.empty() && state_->discordCurrentUser &&
            discordServerLobby_->owner == state_->discordCurrentUser->GetId())
            joinUser = discordServerLobby_->owner;

        if (title != std::string_view(discordActivityTitle_.utf8()) ||
            details != std::string_view(discordActivityDetails_.utf8()) ||
            startTime != discordActivityStartTime_ || party != discordPartySize_ ||
            joinUser != discordActivityJoinUser_ || discordForceUpdateActivity_) {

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

            if (discordServerLobby_)
                activity.GetParty().SetId(Star::to_string(discordServerLobby_->id).c_str());

            if (joinUser) {
                String joinSecret =
                    Star::format("connect:discord_{}_{}_{}", *joinUser, discordServerLobby_->id,
                                 discordServerLobby_->secret);
                activity.GetSecrets().SetJoin(joinSecret.utf8().c_str());
            } else if (std::holds_alternative<HostAddressWithPort>(joinLocation_)) {
                String address = Star::to_string(std::get<HostAddressWithPort>(joinLocation_));
                String joinSecret = Star::format("connect:address_{}", address);
                activity.GetSecrets().SetJoin(joinSecret.utf8().c_str());

                activity.GetParty().SetId(address.utf8().c_str());
            }

            discordForceUpdateActivity_ = false;
            discordPartySize_ = party;
            discordActivityJoinUser_ = joinUser;
            discordActivityTitle_ = std::move(activityTitle);
            discordActivityDetails_ = std::move(activityDetails);
            discordActivityStartTime_ = startTime;
            discordUpdatingActivity_ = true;
            state_->discordCore->ActivityManager().UpdateActivity(activity, [lifetime =
                                                                                 discordLifetime_,
                                                                             &state = *state_](
                                                                                discord::Result
                                                                                    res) {
                // Rich Presence is optional; only a failure to report its diagnostic
                // belongs at the platform's checked error boundary.
                if (auto service = lifetime->service) {
                    std::lock_guard serviceLocker(service->get().mutex_);
                    service->get().discordUpdatingActivity_ = false;
                }
                if (res != discord::Result::Ok) {
                    if (auto logged =
                            state.logger.warn("Failed to set Discord activity (err {})", (int)res);
                        !logged)
                        state.publish_discord_error(
                            StarException(Star::
                                              format("Discord activity failure logging failed: {}",
                                                     logged.error().what()),
                                          ExceptionDiagnostic(
                                              ApplicationException::
                                                  format("Failed to set Discord activity (err {})",
                                                         (int)res))));
                }
            });
        }
    }
#endif
    return {};
}

void PcP2PNetworkingService::set_accepting_p2_p_connections_(bool acceptingP2PConnections) {
    List<std::unique_ptr<P2PSocket>> rejectedConnections;
    {
        std::lock_guard serviceLocker(mutex_);
        acceptingP2PConnections_ = acceptingP2PConnections;
        if (!acceptingP2PConnections_)
            rejectedConnections = std::exchange(pendingIncomingConnections_, {});
    }
    // Socket destructors acquire SDK/service/socket locks in that order.
}

List<std::unique_ptr<P2PSocket>> PcP2PNetworkingService::accept_p2_p_connections() {
    std::lock_guard serviceLocker(mutex_);
    return std::exchange(pendingIncomingConnections_, {});
}

std::expected<P2PNetworkingService::PollEvent, StarException>
PcP2PNetworkingService::poll(PollPhase phase) {
#ifdef STAR_ENABLE_DISCORD_INTEGRATION
    if (phase != PollPhase::Update) {
#else
    if (phase == PollPhase::Join) {
#endif
        std::lock_guard serviceLocker(mutex_);
        if (phase == PollPhase::Join && pendingJoin_) {
            auto join = std::move(*pendingJoin_);
            pendingJoin_.reset();
            return join;
        }
#ifdef STAR_ENABLE_DISCORD_INTEGRATION
        if (auto request = discordJoinRequests_.try_take_back()) {
            auto [promise, reply] = RpcPromise<P2PJoinRequestReply>::make_pair();
            pendingDiscordJoinRequests_.push_back({request->first, std::move(promise)});
            return JoinRequest(std::move(request->second), std::move(reply));
        }
#endif
    }

#ifdef STAR_ENABLE_DISCORD_INTEGRATION
    // Only the poll owner observes delivered requests. SDK callbacks queue new ones
    // separately, so even lazy promise evaluation needs neither platform lock.
    for (auto it = pendingDiscordJoinRequests_.begin(); it != pendingDiscordJoinRequests_.end();) {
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
        it = pendingDiscordJoinRequests_.erase(it);
        std::lock_guard discordLocker(state_->discordMutex);
        if (!state_->discordAvailable)
            continue;
        state_->discordCore->ActivityManager()
            .SendRequestReply(user, reply, [&state = *state_](discord::Result res) {
                if (res != discord::Result::Ok) {
                    if (auto logged =
                            state.logger.warn("Could not deliver Discord join response (err {})",
                                              (int)res);
                        !logged)
                        state.publish_discord_error(std::move(logged.error()));
                }
            });
    }
#endif
    return {};
}

std::expected<std::unique_ptr<P2PSocket>, StarException>
PcP2PNetworkingService::connect_to_peer(P2PNetworkingPeerId peerId) {
#ifdef STAR_ENABLE_STEAM_INTEGRATION
    std::unique_ptr<P2PSocket> retired;
#endif
#ifdef STAR_ENABLE_DISCORD_INTEGRATION
    std::lock_guard discordLocker(state_->discordMutex);
#endif
    std::lock_guard serviceLocker(mutex_);
    auto parsed = parse_peer_(peerId.utf8());
    if (!parsed)
        return std::unexpected(std::move(parsed.error()));
#ifdef STAR_ENABLE_STEAM_INTEGRATION
    if (auto id = std::get_if<std::uint64_t>(&*parsed))
        return std::unique_ptr<P2PSocket>(
            create_steam_p2_p_socket_(CSteamID(static_cast<::uint64>(*id)),
                                      SteamSession::Outgoing, retired));
#endif

#ifdef STAR_ENABLE_DISCORD_INTEGRATION
    if (auto peer = std::get_if<DiscordPeer>(&*parsed); peer && state_->discordAvailable)
        return discord_connect_remote_(*peer);
#endif

    return std::unexpected(ApplicationException("Peer transport unavailable"));
}

auto PcP2PNetworkingService::parse_peer_([[maybe_unused]] std::string_view target) const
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
    if (target.starts_with("steamid_") && state_->steamAvailable) {
        std::uint64_t id = 0;
        if (!positiveId(target.substr(8), id) || !CSteamID(static_cast<::uint64>(id)).IsValid())
            return std::unexpected(ApplicationException("Invalid Steam friend ID"));
        return PeerTarget{id};
    }
#endif
#ifdef STAR_ENABLE_DISCORD_INTEGRATION
    if (target.starts_with("discord_") && discordLobbiesAvailable_) {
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
PcP2PNetworkingService::add_pending_join(std::string_view connectionString) {
    constexpr std::string_view PREFIX = "+platform:";
    if (!connectionString.starts_with(PREFIX))
        return state_->logger.warn("Ignoring malformed platform invitation");
    return queue_invitation_(connectionString.substr(PREFIX.size()));
}

std::expected<void, StarException>
PcP2PNetworkingService::queue_invitation_(std::string_view command) {
    constexpr std::string_view PREFIX = "connect:";
    if (!command.starts_with(PREFIX))
        return state_->logger.warn("Ignoring unknown platform invitation command");
    auto target = command.substr(PREFIX.size());
    if (target.starts_with("address_")) {
        auto address = HostAddressWithPort::lookup(String(target.substr(8)));
        if (!address)
            return state_->logger.warn_exception("Ignoring invalid platform invitation address",
                                                 ExceptionDiagnostic(address.error()));
        std::lock_guard serviceLocker(mutex_);
        pendingJoin_ = std::move(*address);
    } else {
        std::lock_guard serviceLocker(mutex_);
        if (auto parsed = parse_peer_(target); !parsed)
            return state_->logger.warn_exception("Ignoring invalid platform invitation",
                                                 ExceptionDiagnostic(parsed.error()));
        pendingJoin_ = P2PNetworkingPeerId(target);
    }
    return {};
}

#ifdef STAR_ENABLE_STEAM_INTEGRATION

PcP2PNetworkingService::SteamP2PSocket::~SteamP2PSocket() {
    auto& service = parent.get();
    std::lock_guard serviceLocker(service.mutex_);
    auto current = service.steamSockets_.find(steamId.ConvertToUint64());
    if (current == service.steamSockets_.end() || current->second != this)
        return;
    service.steamSockets_.erase(current);
    std::lock_guard socketLocker(mutex);
    service.steam_close_socket_(*this);
}

bool PcP2PNetworkingService::SteamP2PSocket::is_open() {
    std::lock_guard socketLocker(mutex);
    return connected;
}

std::expected<bool, StarException>
PcP2PNetworkingService::SteamP2PSocket::send_message(ByteArray const& message) {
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
PcP2PNetworkingService::SteamP2PSocket::receive_message() {
    std::unique_lock socketLocker(mutex);
    if (error)
        return std::unexpected(*error);
    if (incoming.empty() && connected) {
        socketLocker.unlock();
        {
            std::lock_guard serviceLocker(parent.get().mutex_);
            auto received = parent.get().steam_receive_all_();
            if (!received)
                return std::unexpected(std::move(received.error()));
        }

        socketLocker.lock();
        if (error)
            return std::unexpected(*error);
    }

    return pop_message(incoming);
}

auto PcP2PNetworkingService::create_steam_p2_p_socket_(CSteamID steamId, SteamSession session,
                                                       std::unique_ptr<P2PSocket>& retired)
    -> std::unique_ptr<SteamP2PSocket> {
    auto socket = std::make_unique<SteamP2PSocket>(*this);
    auto [current, inserted] = steamSockets_.try_emplace(steamId.ConvertToUint64(), socket.get());
    if (!inserted) {
        auto& old = *current->second;
        {
            std::lock_guard socketLocker(old.mutex);
            if (session == SteamSession::Accepted)
                old.connected = false;  // The replacement owns the already accepted SDK session.
            else
                steam_close_socket_(old);
        }

        // A superseded admission must not be returned alongside its replacement.
        // Move it out before erasing so the caller destroys it after releasing the locks.
        auto pending = std::ranges::find(pendingIncomingConnections_, &old,
                                         &std::unique_ptr<P2PSocket>::get);
        if (pending != pendingIncomingConnections_.end()) {
            retired = std::move(*pending);
            pendingIncomingConnections_.erase(pending);
        }
        current->second = socket.get();
    }

    socket->steamId = steamId;
    socket->connected = true;
    return socket;
}

std::expected<void, StarException>
PcP2PNetworkingService::steam_on_connection_failure_(P2PSessionConnectFail_t& callback) {
    std::lock_guard serviceLocker(mutex_);
    auto logged = state_->logger.warn("Connection with Steam user {} failed (error code: {})",
                                      callback.m_steamIDRemote.ConvertToUint64(),
                                      callback.m_eP2PSessionError);
    if (auto current = steamSockets_.find(callback.m_steamIDRemote.ConvertToUint64());
        current != steamSockets_.end() && current->second->connected) {
        auto& socket = *current->second;
        std::lock_guard socketLocker(socket.mutex);
        socket.error =
            ApplicationException::format("Connection with Steam user {} failed (error code: {})",
                                         callback.m_steamIDRemote.ConvertToUint64(),
                                         callback.m_eP2PSessionError);
        // Keep the identity of a failed admission until it is claimed or superseded.
        steam_close_socket_(socket);
    }
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    return {};
}

std::expected<void, StarException>
PcP2PNetworkingService::steam_on_join_requested_(GameRichPresenceJoinRequested_t& callback) {
    return add_pending_join(callback.m_rgchConnect);
}

std::expected<void, StarException>
PcP2PNetworkingService::steam_on_session_request_(P2PSessionRequest_t& callback) {
    std::unique_ptr<P2PSocket> retired;
    std::lock_guard serviceLocker(mutex_);
    // Not sure whether this HasFriend call is actually necessary, or whether
    // non-friends can even initiate P2P sessions.
    if (acceptingP2PConnections_ &&
        SteamAPI_ISteamFriends_HasFriend(SteamAPI_SteamFriends(),
                                         callback.m_steamIDRemote.ConvertToUint64(),
                                         k_EFriendFlagImmediate)) {
        if (SteamAPI_ISteamNetworking_AcceptP2PSessionWithUser(SteamAPI_SteamNetworking(),
                                                               callback.m_steamIDRemote
                                                                   .ConvertToUint64())) {
            pendingIncomingConnections_.push_back(
                create_steam_p2_p_socket_(callback.m_steamIDRemote, SteamSession::Accepted,
                                          retired));
            return state_->logger.info("Accepted Steam P2P connection with user {}",
                                       callback.m_steamIDRemote.ConvertToUint64());
        } else {
            return state_->logger.error("Accepting Steam P2P connection from user {} failed!",
                                        callback.m_steamIDRemote.ConvertToUint64());
        }
    } else {
        return state_->logger.error("Ignoring Steam P2P connection from user {}",
                                    callback.m_steamIDRemote.ConvertToUint64());
    }
    return {};
}

void PcP2PNetworkingService::steam_close_socket_(SteamP2PSocket& socket) {
    if (!socket.connected)
        return;
    auto logged = state_->logger.info("Closing P2P connection with Steam user {}",
                                      socket.steamId.ConvertToUint64());
    if (!logged)
        EmergencyLog::error("Could not log Steam socket cleanup: {}", logged.error().what());
    socket.connected = false;
    SteamAPI_ISteamNetworking_CloseP2PSessionWithUser(SteamAPI_SteamNetworking(),
                                                      socket.steamId.ConvertToUint64());
}

std::expected<void, StarException> PcP2PNetworkingService::steam_receive_all_() {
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
        if (auto current = steamSockets_.find(messageRemoteUser.ConvertToUint64());
            current != steamSockets_.end() && current->second->connected) {
            auto& socket = *current->second;
            std::lock_guard socketLocker(socket.mutex);
            socket.incoming.push_back(std::move(data));
        }
    }
    return {};
}

#endif

#ifdef STAR_ENABLE_DISCORD_INTEGRATION

PcP2PNetworkingService::DiscordP2PSocket::~DiscordP2PSocket() {
    if (!lifetime)
        return;
    std::lock_guard discordLocker(state->discordMutex);
    if (auto service = lifetime->service) {
        std::lock_guard serviceLocker(service->get().mutex_);
        std::lock_guard socketLocker(mutex);
        service->get().discord_close_socket_(*this);
    }
}

bool PcP2PNetworkingService::DiscordP2PSocket::is_open() {
    std::lock_guard socketLocker(mutex);
    return mode != DiscordSocketMode::Disconnected;
}

std::expected<bool, StarException>
PcP2PNetworkingService::DiscordP2PSocket::send_message(ByteArray const& message) {
    std::lock_guard discordLocker(state->discordMutex);
    std::lock_guard socketLocker(mutex);
    if (error)
        return std::unexpected(*error);
    if (!state->discordAvailable || !lifetime->service || mode != DiscordSocketMode::Connected)
        return false;

    discord::Result res =
        state->discordCore->LobbyManager().SendNetworkMessage(lobbyId, remoteUserId,
                                                              DISCORD_MAIN_NETWORK_CHANNEL,
                                                              (std::uint8_t*)message.span().data(),
                                                              message.size());
    if (state->discord_stopped(res))
        return false;
    if (res != discord::Result::Ok)
        return std::unexpected(
            ApplicationException::format("discord::Network::Send returned error (err {})",
                                         (int)res));

    return true;
}

std::expected<std::optional<ByteArray>, StarException>
PcP2PNetworkingService::DiscordP2PSocket::receive_message() {
    std::lock_guard socketLocker(mutex);
    if (error)
        return std::unexpected(*error);
    return pop_message(incoming);
}

void PcP2PNetworkingService::discord_release_lobby_() {
    auto lobby = std::move(*discordServerLobby_);
    discordServerLobby_.reset();
    discordForceUpdateActivity_ = true;
    if (!state_->discordAvailable)
        return;
    auto res = state_->discordCore->LobbyManager().DisconnectNetwork(lobby.id);
    if (state_->discord_stopped(res))
        return;
    if (res != discord::Result::Ok)
        record_discord_callback_error(*state_,
                                      ApplicationException::format("Could not disconnect Discord "
                                                                   "lobby network {} (err {})",
                                                                   lobby.id, (int)res));
    if (lobby.secret.empty())
        disconnect_discord_lobby(*state_, lobby.id);
    else
        delete_discord_lobby(*state_, lobby.id);
}

void PcP2PNetworkingService::discord_close_socket_(DiscordP2PSocket& socket) {
    if (socket.mode != DiscordSocketMode::Disconnected) {
        discordOpenSockets_.remove(socket.remoteUserId);

        if (socket.mode == DiscordSocketMode::Connected && discordOpenSockets_.empty() &&
            discordServerLobby_ && discordServerLobby_->id == socket.lobbyId &&
            (discordServerLobby_->secret.empty() ||
             !std::holds_alternative<JoinLocal>(joinLocation_)))
            discord_release_lobby_();

        socket.mode = DiscordSocketMode::Disconnected;
    }
}

std::expected<std::unique_ptr<P2PSocket>, StarException>
PcP2PNetworkingService::discord_connect_remote_(DiscordPeer const& peer) {
    auto remoteUserId = peer.user;
    auto lobbyId = peer.lobby;
    if (auto logged = state_->logger.info("Connecting to Discord lobby {}", lobbyId); !logged)
        return std::unexpected(std::move(logged.error()));
    if (auto oldSocket = discordOpenSockets_.find_ref(remoteUserId)) {
        std::lock_guard socketLocker(oldSocket->get().get().mutex);
        discord_close_socket_(oldSocket->get().get());
    }

    std::unique_ptr<DiscordP2PSocket> socket(new DiscordP2PSocket);
    socket->state = state_;
    socket->lifetime = discordLifetime_;
    socket->connectionGeneration = ++discordConnectionGeneration_;
    socket->mode = DiscordSocketMode::Startup;
    socket->remoteUserId = remoteUserId;
    socket->lobbyId = lobbyId;
    discordOpenSockets_.insert_or_assign(remoteUserId, std::ref(*socket));

    state_->discordCore->LobbyManager()
        .ConnectLobby(lobbyId, peer.secret.data(),
                      [lifetime = discordLifetime_, &state = *state_, remoteUserId, lobbyId,
                       generation = socket->connectionGeneration](discord::Result res,
                                                                  discord::Lobby const&) {
                          if (state.discord_stopped(res))
                              return;
                          auto service = lifetime->service;
                          if (!service) {
                              if (res == discord::Result::Ok)
                                  disconnect_discord_lobby(state, lobbyId);
                              return;
                          }
                          std::lock_guard serviceLocker(service->get().mutex_);
                          auto socketRef =
                              service->get().discordOpenSockets_.find_ref(remoteUserId);
                          if (!socketRef ||
                              socketRef->get().get().connectionGeneration != generation) {
                              if (res == discord::Result::Ok) {
                                  // A replacement connection to this lobby owns the shared membership.
                                  auto& current = service->get();
                                  if ((!current.discordServerLobby_ ||
                                       current.discordServerLobby_->id != lobbyId) &&
                                      std::ranges::none_of(current.discordOpenSockets_,
                                                           [lobbyId](auto const& entry) {
                                                               return entry.second.get().lobbyId ==
                                                                      lobbyId;
                                                           }))
                                      disconnect_discord_lobby(state, lobbyId);
                              }
                              return;
                          }
                          auto& socket = socketRef->get().get();
                          std::lock_guard socketLocker(socket.mutex);
                          if (res != discord::Result::Ok) {
                              socket.error = ApplicationException::
                                  format("Discord lobby {} connection failed (err {})", lobbyId,
                                         (int)res);
                              service->get().discord_close_socket_(socket);
                              return;
                          }
                          res = state.discordCore->LobbyManager().ConnectNetwork(lobbyId);
                          if (state.discord_stopped(res))
                              return;
                          if (res != discord::Result::Ok) {
                              socket.error = ApplicationException::
                                  format("Discord lobby {} network connection failed (err {})",
                                         lobbyId, (int)res);
                              service->get().discord_close_socket_(socket);
                              disconnect_discord_lobby(state, lobbyId);
                              return;
                          }
                          res =
                              state.discordCore->LobbyManager()
                                  .OpenNetworkChannel(lobbyId, DISCORD_MAIN_NETWORK_CHANNEL, true);
                          if (state.discord_stopped(res))
                              return;
                          if (res != discord::Result::Ok) {
                              socket.error = ApplicationException::
                                  format("Discord lobby {} channel opening failed (err {})",
                                         lobbyId, (int)res);
                              auto disconnectResult =
                                  state.discordCore->LobbyManager().DisconnectNetwork(lobbyId);
                              if (state.discord_stopped(disconnectResult))
                                  return;
                              if (disconnectResult != discord::Result::Ok)
                                  record_discord_callback_error(state,
                                                                ApplicationException::
                                                                    format("Could not disconnect "
                                                                           "Discord lobby network "
                                                                           "{} "
                                                                           "(err {})",
                                                                           lobbyId,
                                                                           (int)disconnectResult));
                              service->get().discord_close_socket_(socket);
                              disconnect_discord_lobby(state, lobbyId);
                              return;
                          }
                          socket.mode = DiscordSocketMode::Connected;
                          if (auto logged = state.logger.info("Discord P2P connection opened to "
                                                              "remote user {} via lobby {}",
                                                              remoteUserId, lobbyId);
                              !logged)
                              state.publish_discord_error(std::move(logged.error()));
                          service->get().discordServerLobby_ = DiscordLobby{lobbyId, {}, {}};
                          service->get().discordForceUpdateActivity_ = true;
                      });

    return std::unique_ptr<P2PSocket>(std::move(socket));
}

void PcP2PNetworkingService::discord_on_receive_message_(discord::LobbyId lobbyId,
                                                         discord::UserId userId,
                                                         discord::NetworkChannelId channel,
                                                         std::span<std::uint8_t const> data) {
    std::lock_guard serviceLocker(mutex_);

    if (!discordServerLobby_ || lobbyId != discordServerLobby_->id) {
        record_discord_callback_error(*state_,
                                      ApplicationException::
                                          format("Received message from unexpected lobby {}",
                                                 lobbyId));
        return;
    }

    if (auto socket = discordOpenSockets_.find_ref(userId)) {
        if (channel == DISCORD_MAIN_NETWORK_CHANNEL) {
            std::lock_guard socketLocker(socket->get().get().mutex);
            socket->get().get().incoming.push_back(
                ByteArray(std::span(reinterpret_cast<char const*>(data.data()), data.size())));
        } else {
            record_discord_callback_error(*state_, ApplicationException::
                                                       format("Received Discord message on "
                                                              "unexpected channel {}, ignoring",
                                                              channel));
        }
    }
}

void PcP2PNetworkingService::discord_on_lobby_member_connect_(discord::LobbyId lobbyId,
                                                              discord::UserId userId) {
    std::lock_guard serviceLocker(mutex_);
    // Admission policy does not invalidate established sockets.
    if (acceptingP2PConnections_ && discordServerLobby_ && discordServerLobby_->id == lobbyId &&
        !discordServerLobby_->secret.empty() && state_->discordCurrentUser &&
        discordServerLobby_->owner == state_->discordCurrentUser->GetId() &&
        userId != discordServerLobby_->owner) {
        if (!discordOpenSockets_.contains(userId)) {
            std::unique_ptr<DiscordP2PSocket> socket(new DiscordP2PSocket);
            socket->state = state_;
            socket->lifetime = discordLifetime_;
            socket->lobbyId = lobbyId;
            socket->remoteUserId = userId;
            socket->mode = DiscordSocketMode::Connected;

            discordOpenSockets_.insert_or_assign(userId, std::ref(*socket));
            pendingIncomingConnections_.push_back(std::move(socket));
            if (auto logged =
                    state_->logger.info("Accepted new Discord connection from remote user {}",
                                        userId);
                !logged)
                state_->publish_discord_error(std::move(logged.error()));
        }
    }
}

void PcP2PNetworkingService::discord_on_lobby_member_update_(discord::LobbyId lobbyId,
                                                             discord::UserId userId) {
    discord_on_lobby_member_connect_(lobbyId, userId);
}

void PcP2PNetworkingService::discord_on_lobby_member_disconnect_(discord::LobbyId lobbyId,
                                                                 discord::UserId userId) {
    std::lock_guard serviceLocker(mutex_);
    if (discordServerLobby_ && discordServerLobby_->id == lobbyId) {
        if (auto socket = discordOpenSockets_.find_ref(userId)) {
            std::lock_guard socketLocker(socket->get().get().mutex);
            discord_close_socket_(socket->get().get());
        }
    }
}

#endif

std::expected<void, StarException>
PcP2PNetworkingService::set_join_location_(JoinTarget const& location) {
#ifdef STAR_ENABLE_DISCORD_INTEGRATION
    std::lock_guard discordLocker(state_->discordMutex);
#endif
    std::lock_guard serviceLocker(mutex_);

    bool changed = location != joinLocation_;
#ifdef STAR_ENABLE_DISCORD_INTEGRATION
    bool retainLobby = discordServerLobby_ && !discordOpenSockets_.empty();
    bool canHost = state_->discordAvailable && state_->discordCurrentUser &&
                   discordLobbiesAvailable_ && !retainLobby;
    bool replaceOwner = canHost && discordServerLobby_ && !discordServerLobby_->secret.empty() &&
                        discordServerLobby_->owner != state_->discordCurrentUser->GetId();
    if (!changed && !(std::holds_alternative<JoinLocal>(location) && canHost &&
                      (discordHostDeferred_ || replaceOwner)))
        return {};
#else
    if (!changed)
        return {};
#endif
#ifdef STAR_ENABLE_DISCORD_INTEGRATION
    std::optional<discord::LobbyTransaction> createLobby;
    if (canHost && std::holds_alternative<JoinLocal>(location)) {
        createLobby.emplace();
        auto result = state_->discordCore->LobbyManager().GetLobbyCreateTransaction(&*createLobby);
        if (result != discord::Result::Ok && !state_->discord_stopped(result))
            return std::unexpected(
                ApplicationException::
                    format("discord::Lobbies::CreateLobbyTransaction failed (err {})",
                           (int)result));
        if (state_->discordAvailable) {
            result = createLobby->SetCapacity(std::get<JoinLocal>(location).capacity);
            if (result != discord::Result::Ok && !state_->discord_stopped(result))
                return std::unexpected(
                    ApplicationException::format("Discord lobby capacity was rejected (err {})",
                                                 (int)result));
        }
        if (state_->discordAvailable) {
            result = createLobby->SetType(discord::LobbyType::Private);
            if (result != discord::Result::Ok && !state_->discord_stopped(result))
                return std::unexpected(
                    ApplicationException::format("Discord lobby type was rejected (err {})",
                                                 (int)result));
        }
    }
#endif

#ifdef STAR_ENABLE_STEAM_INTEGRATION
    if (changed && state_->steamAvailable) {
        if (std::holds_alternative<JoinUnavailable>(location)) {
            if (auto logged = state_->logger.info("Clearing Steam rich presence connection");
                !logged)
                return std::unexpected(std::move(logged.error()));
            if (!SteamAPI_ISteamFriends_SetRichPresence(SteamAPI_SteamFriends(), "connect", ""))
                return std::unexpected(
                    ApplicationException("Steam rejected clearing rich presence"));

        } else if (std::holds_alternative<JoinLocal>(location)) {
            auto steamId = SteamAPI_ISteamUser_GetSteamID(SteamAPI_SteamUser());
            if (auto logged =
                    state_->logger.info("Setting Steam rich presence connection as steamid_{}",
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
                    state_->logger.info("Setting Steam rich presence connection as address_{}",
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
    joinLocation_ = location;

#ifdef STAR_ENABLE_DISCORD_INTEGRATION
    ++discordLobbyGeneration_;
    discordForceUpdateActivity_ = true;
    if (state_->discordAvailable && discordLobbiesAvailable_) {
        discordHostDeferred_ = std::holds_alternative<JoinLocal>(location) && !createLobby;
        if (discordServerLobby_ && !retainLobby)
            discord_release_lobby_();

        if (createLobby && state_->discordAvailable) {
            state_->discordCore->LobbyManager()
                .CreateLobby(*createLobby, [lifetime = discordLifetime_, &state = *state_,
                                            generation =
                                                discordLobbyGeneration_](discord::Result res,
                                                                         discord::Lobby const&
                                                                             lobby) {
                    if (state.discord_stopped(res))
                        return;
                    auto service = lifetime->service;
                    if (!service) {
                        if (res == discord::Result::Ok)
                            delete_discord_lobby(state, lobby.GetId());
                        return;
                    }
                    std::lock_guard serviceLocker(service->get().mutex_);
                    if (generation != service->get().discordLobbyGeneration_) {
                        if (res == discord::Result::Ok)
                            delete_discord_lobby(state, lobby.GetId());
                        return;
                    }
                    if (res == discord::Result::InvalidCommand) {
                        service->get().discordLobbiesAvailable_ = false;
                        service->get().discordForceUpdateActivity_ = true;
                        if (auto logged = state.logger.warn(
                                "Discord client does not support lobby networking; disabling "
                                "Discord lobbies for this session (Rich Presence and other "
                                "networking remain available)");
                            !logged)
                            state.publish_discord_error(std::move(logged.error()));
                        return;
                    }
                    if (res != discord::Result::Ok) {
                        record_discord_callback_error(state, ApplicationException::
                                                                 format("Failed to create Discord "
                                                                        "lobby (err {})",
                                                                        (int)res));
                        return;
                    }
                    auto lobbyId = lobby.GetId();
                    res = state.discordCore->LobbyManager().ConnectNetwork(lobbyId);
                    if (state.discord_stopped(res))
                        return;
                    if (res == discord::Result::Ok) {
                        res = state.discordCore->LobbyManager()
                                  .OpenNetworkChannel(lobbyId, DISCORD_MAIN_NETWORK_CHANNEL, true);
                        if (res == discord::Result::Ok) {
                            service->get().discordServerLobby_ =
                                DiscordLobby{lobbyId, String(std::string_view(lobby.GetSecret())),
                                             lobby.GetOwnerId()};
                            service->get().discordForceUpdateActivity_ = true;
                            return;
                        }
                        if (state.discord_stopped(res))
                            return;
                        record_discord_callback_error(state,
                                                      ApplicationException::
                                                          format("Failed to open Discord main "
                                                                 "network channel (err {})",
                                                                 (int)res));
                        auto disconnectResult =
                            state.discordCore->LobbyManager().DisconnectNetwork(lobbyId);
                        if (state.discord_stopped(disconnectResult))
                            return;
                        if (disconnectResult != discord::Result::Ok)
                            record_discord_callback_error(state,
                                                          ApplicationException::
                                                              format("Could not disconnect Discord "
                                                                     "lobby network {} (err {})",
                                                                     lobbyId,
                                                                     (int)disconnectResult));
                    } else {
                        record_discord_callback_error(state,
                                                      ApplicationException::
                                                          format("Failed to join Discord lobby "
                                                                 "network (err {})",
                                                                 (int)res));
                    }
                    delete_discord_lobby(state, lobbyId);
                });
        }
    }
#endif
    return {};
}

}  // namespace Star
