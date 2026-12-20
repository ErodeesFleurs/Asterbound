module;

import std;
import star.format;

import star.byte_array;
import star.list;
import star.string;
import star.strong_typedef;
import star.rpc_promise;

import star.host_address;

namespace Star {

enum class P2PJoinRequestReply {
    No,
    Yes,
    Ignore,
};

// P2P networking is assumed to be guaranteed in order delivery of arbitrarily
// sized messages.  Neither the P2PSocket or the P2PNetworkingService are
// assumed to be thread safe interfaces, but access to independent P2PSockets
// from different threads or access to a P2PSocket and the P2PNetworkingService
// from different threads is assumed to be safe.
class P2PSocket {
public:
    virtual ~P2PSocket() = default;

    virtual bool is_open() = 0;
    [[nodiscard]] virtual std::expected<bool, StarException>
    send_message(ByteArray const& message) = 0;
    [[nodiscard]] virtual std::expected<std::optional<ByteArray>, StarException>
    receive_message() = 0;
};

template <typename BaseType>
struct P2PNetworkingPeerIdWrapper : BaseType {
    using BaseType::BaseType;

    P2PNetworkingPeerIdWrapper() : BaseType() {}

    P2PNetworkingPeerIdWrapper(P2PNetworkingPeerIdWrapper const& nt) : BaseType(nt) {}

    P2PNetworkingPeerIdWrapper(P2PNetworkingPeerIdWrapper&& nt) : BaseType(std::move(nt)) {}

    explicit P2PNetworkingPeerIdWrapper(BaseType const& bt) : BaseType(bt) {}

    explicit P2PNetworkingPeerIdWrapper(BaseType&& bt) : BaseType(std::move(bt)) {}

    P2PNetworkingPeerIdWrapper& operator=(P2PNetworkingPeerIdWrapper const& rhs) {
        BaseType::operator=(rhs);
        return *this;
    }

    P2PNetworkingPeerIdWrapper& operator=(P2PNetworkingPeerIdWrapper&& rhs) {
        BaseType::operator=(std::move(rhs));
        return *this;
    }

    template <class Arg>
    P2PNetworkingPeerIdWrapper& operator=(Arg&& other) {
        static_assert(std::is_base_of_v<BaseType, std::decay_t<Arg>> == false ||
                          std::is_same_v<P2PNetworkingPeerIdWrapper, std::decay_t<Arg>>,
                      "P2PNetworkingPeerId can not implicitly be assigned from String-derived "
                      "classes or strong String typedefs");

        BaseType::operator=(std::forward<Arg>(other));
        return *this;
    }
};
using P2PNetworkingPeerId = P2PNetworkingPeerIdWrapper<String>;

// API for platform specific peer to peer multiplayer services.
class P2PNetworkingService {
public:
    virtual ~P2PNetworkingService() = default;

    struct JoinUnavailable {
        bool operator==(JoinUnavailable const&) const = default;
    };
    struct JoinLocal {
        std::uint32_t capacity;
        bool operator==(JoinLocal const&) const = default;
    };
    using JoinTarget = std::variant<JoinUnavailable, JoinLocal, HostAddressWithPort>;

    // Update direct admission (including rejecting pending sockets) before publishing the target.
    [[nodiscard]] virtual std::expected<void, StarException>
    set_join_policy(bool accepting, JoinTarget const& target) = 0;
    // On exit, withdraw the advertised target first, then close admission even on failure.
    [[nodiscard]] virtual std::expected<void, StarException> withdraw_join_policy() = 0;

    // Updates rich presence activity info
    [[nodiscard]] virtual std::expected<void, StarException>
    set_activity_data(std::string_view title, std::string_view details, std::int64_t startTime,
                      std::optional<std::pair<std::uint16_t, std::uint16_t>>) = 0;

    using JoinDestination = std::variant<P2PNetworkingPeerId, HostAddressWithPort>;
    using JoinRequest = std::pair<String, RpcPromiseKeeper<P2PJoinRequestReply>>;
    using PollEvent = std::variant<std::monostate, JoinDestination, JoinRequest>;
    enum class PollPhase { Join, Request, Update };

    // Run from the given phase until the first event or the end of the update.
    // The owner handles an event before polling again from the following phase.
    [[nodiscard]] virtual std::expected<PollEvent, StarException>
    poll(PollPhase phase = PollPhase::Join) = 0;

    template <typename HandleJoin, typename HandleRequest>
    [[nodiscard]] std::expected<void, StarException> poll_events(HandleJoin&& handleJoin,
                                                                 HandleRequest&& handleRequest) {
        for (auto phase = PollPhase::Join;;) {
            auto event = poll(phase);
            if (!event)
                return std::unexpected(std::move(event.error()));
            if (auto join = std::get_if<JoinDestination>(&*event)) {
                if (auto handled = handleJoin(std::move(*join)); !handled)
                    return handled;
                phase = PollPhase::Request;
            } else if (auto request = std::get_if<JoinRequest>(&*event)) {
                if (auto handled = handleRequest(std::move(*request)); !handled)
                    return handled;
                phase = PollPhase::Update;
            } else {
                return {};
            }
        }
    }

    virtual List<std::unique_ptr<P2PSocket>> accept_p2_p_connections() = 0;

    [[nodiscard]] virtual std::expected<std::unique_ptr<P2PSocket>, StarException>
    connect_to_peer(P2PNetworkingPeerId peerId) = 0;
};

};  // namespace Star

export module star.p2p_networking_service;

export namespace Star {
using ::Star::P2PSocket;
using ::Star::P2PNetworkingService;
using ::Star::P2PJoinRequestReply;
using ::Star::P2PNetworkingPeerId;
using ::Star::P2PNetworkingPeerIdWrapper;
}  // namespace Star
