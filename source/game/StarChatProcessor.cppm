module;
import star.format;
import std;
import star.string;
import star.list;
import star.map;
import star.json;

import star.rpc_promise;
import star.game_types;
import star.message_types;
import star.chat_types;
import star.set;
import star.small_vector;

namespace Star {

// Handles all chat routing and command parsing for client / server chat.
// Thread safe.
class ChatProcessor {
public:
    static constexpr std::string_view SERVER_NICK = "server";

    // Strip the escape from //text. A single leading slash is a command.
    static std::optional<std::string_view> chat_text(std::string_view bytes) {
        if (bytes.starts_with('/')) {
            bytes.remove_prefix(1);
            if (!bytes.starts_with('/'))
                return {};
        }
        return bytes;
    }

    static String unknown_command(String const& command);

    // CommandHandler is passed the origin connection, the command portion
    // excluding the '/' character, and the remaining command line in full.
    using CommandHandler =
        std::function<std::expected<ServerCommandResult, StarException>(ConnectionId, String,
                                                                        String)>;

    using CreationTime =
        std::chrono::time_point<std::chrono::steady_clock, std::chrono::milliseconds>;
    using PlayerList = List<std::pair<String, CreationTime>>;

    [[nodiscard]] std::expected<String, StarException>
    connect_client(ConnectionId clientId, String nick = {},
                   CreationTime created = std::chrono::time_point_cast<std::chrono::milliseconds>(
                       std::chrono::steady_clock::now()));
    PlayerList query_players(std::size_t limit) const;
    // Returns any pending messages.
    [[nodiscard]] std::expected<List<ChatReceivedMessage>, StarException>
    disconnect_client(ConnectionId clientId);

    List<ConnectionId> clients() const;
    bool has_client(ConnectionId clientId) const;

    // Clears all clients and channels
    void reset();

    // Will return nothing if nick is not found.
    std::optional<ConnectionId> find_nick(String const& nick) const;
    [[nodiscard]] std::expected<String, StarException> connection_nick(ConnectionId clientId) const;
    [[nodiscard]] std::expected<String, StarException> renick(ConnectionId clientId,
                                                              String const& nick);

    // True only if a connected client's membership changed.
    bool join_channel(ConnectionId clientId, String const& channelName);
    bool leave_channel(ConnectionId clientId, String const& channelName);
    // Keep the world subscription if present, replace other subscriptions with the party.
    void reconcile_channels(ConnectionId clientId, std::string_view worldChannel,
                            std::optional<std::string_view> partyChannel);

    // Channel snapshots do not guarantee an order.
    StringList client_channels(ConnectionId clientId) const;
    StringList active_channels() const;

    [[nodiscard]] std::expected<void, StarException>
    broadcast(ConnectionId source, String const& text, JsonObject data = {});
    [[nodiscard]] std::expected<void, StarException>
    message(ConnectionId source, MessageContext::Mode mode, String const& channelName,
            String const& text, JsonObject data = {});
    [[nodiscard]] std::expected<void, StarException>
    whisper(ConnectionId source, ConnectionId target, String const& text, JsonObject data = {});

    [[nodiscard]] std::expected<void, StarException> admin_broadcast(String const& text);
    [[nodiscard]] std::expected<void, StarException>
    admin_message(MessageContext::Mode mode, String const& channelName, String const& text);
    [[nodiscard]] std::expected<void, StarException> admin_whisper(ConnectionId target,
                                                                   String const& text);

    [[nodiscard]] std::expected<List<ChatReceivedMessage>, StarException>
    pull_pending_messages(ConnectionId clientId);

    void set_command_handler(CommandHandler handler);
    void clear_command_handler();
    [[nodiscard]] std::expected<void, StarException> update_promises();
private:
    using Channels = StableStringMap<Set<ConnectionId>>;
    using Channel = Channels::value_type;

    struct ClientInfo {
        String nick;
        CreationTime created;
        List<ChatReceivedMessage> pendingMessages;
        SmallVector<std::reference_wrapper<Channel>, 2> channels{};
    };
    struct PendingCommand {
        std::weak_ptr<ClientInfo> recipient;
        RpcPromise<String> promise;
    };
    enum class Audience { All, Channel, Whisper };

    [[nodiscard]] std::unique_lock<std::recursive_mutex> lock_() const;
    String unique_nick_(String nick, ConnectionId owner) const;
    [[nodiscard]] std::expected<String, StarException> renick_locked_(ConnectionId clientId,
                                                                      String const& nick);
    bool join_channel_locked_(ConnectionId clientId, ClientInfo& client,
                              std::string_view channelName);
    void remove_channel_member_(ConnectionId clientId, Channel& channel);
    [[nodiscard]] std::expected<void, StarException>
    send_locked_(std::unique_lock<std::recursive_mutex>& guard, Audience audience,
                 ConnectionId source, ConnectionId target, MessageContext context,
                 String const& text, JsonObject data);
    [[nodiscard]] std::expected<void, StarException>
    handle_command_(std::unique_lock<std::recursive_mutex>& guard, ConnectionId source,
                    std::weak_ptr<ClientInfo> recipient, String commandLine);

    // The externally supplied handler can synchronously route another message.
    mutable std::recursive_mutex mutex_;
    // Map nodes keep each client's subscribed channel references valid across rehashes.
    Channels channels_;
    HashMap<ConnectionId, std::shared_ptr<ClientInfo>> clients_;
    StringMap<ConnectionId> nicks_;
    struct InstalledHandler {
        explicit InstalledHandler(CommandHandler function) : invoke(std::move(function)) {}
        CommandHandler invoke;
        std::recursive_mutex mutex;
    };
    std::shared_ptr<InstalledHandler> commandHandler_;
    std::list<PendingCommand> commandPromises_;
    bool polling_ = false;
};

}  // namespace Star

export module star.chat_processor;

export namespace Star {
using ::Star::ChatProcessor;
}
