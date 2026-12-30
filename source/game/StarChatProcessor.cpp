import std;
import star.string;
import star.list;
import star.format;
import star.json;
import star.map;
import star.message_types;
import star.rpc_promise;
import star.game_types;
import star.chat_types;
import star.set;
import star.small_vector;
import star.thread;

import star.chat_processor;

import star.algorithm;
namespace Star {

std::unique_lock<std::recursive_mutex> ChatProcessor::lock_() const {
    std::unique_lock guard(mutex_, std::defer_lock);
    lock_with_diagnostics(guard);
    return guard;
}

String ChatProcessor::unique_nick_(String nick, ConnectionId owner) const {
    for (;;) {
        auto taken = nicks_.find(nick);
        if (nick != SERVER_NICK && (taken == nicks_.end() || taken->second == owner))
            return nick;
        nick.append("_");
    }
}

std::expected<String, StarException>
ChatProcessor::connect_client(ConnectionId clientId, String nick, CreationTime created) {
    auto guard = lock_();
    if (clientId == SERVER_CONNECTION_ID || clients_.contains(clientId))
        return std::unexpected(
            StarException(Star::format("Chat connection {} is already in use", clientId)));
    if (nick.empty())
        nick = Star::format("Player_{}", clientId);
    nick = unique_nick_(std::move(nick), clientId);
    auto session = std::make_shared<ClientInfo>(nick, created, List<ChatReceivedMessage>{});
    clients_.try_emplace(clientId, std::move(session));
    nicks_.try_emplace(nick, clientId);
    if (clients_.size() > 1) {
        ChatReceivedMessage notice{{MessageContext::Broadcast},
                                   SERVER_CONNECTION_ID,
                                   SERVER_NICK,
                                   Star::format("Player '{}' connected", nick)};
        for (auto const& [peer, client] : clients_)
            if (peer != clientId)
                client->pendingMessages.push_back(notice);
    }
    return nick;
}

std::expected<List<ChatReceivedMessage>, StarException>
ChatProcessor::disconnect_client(ConnectionId clientId) {
    std::list<PendingCommand> retired;
    auto guard = lock_();
    auto session = clients_.extract_value(clientId);
    if (!session)
        return std::unexpected(std::move(session.error()));
    auto& client = **session;
    nicks_.remove(client.nick);
    while (!client.channels.empty()) {
        auto last = client.channels.end() - 1;
        auto& channel = last->get();
        client.channels.erase(last);
        remove_channel_member_(clientId, channel);
    }
    if (!clients_.empty()) {
        ChatReceivedMessage notice{{MessageContext::Broadcast},
                                   SERVER_CONNECTION_ID,
                                   SERVER_NICK,
                                   Star::format("Player '{}' disconnected", client.nick)};
        for (auto const& peer : clients_)
            peer.second->pendingMessages.push_back(notice);
    }
    auto messages = std::move(client.pendingMessages);
    session->reset();
    // Detach all abandoned observations before releasing any callback captures:
    // capture destruction can itself enter the processor.
    for (auto it = commandPromises_.begin(); it != commandPromises_.end();) {
        auto entry = it++;
        if (entry->recipient.expired())
            retired.splice(retired.end(), commandPromises_, entry);
    }
    return messages;
}

ChatProcessor::PlayerList ChatProcessor::query_players(std::size_t limit) const {
    auto guard = lock_();
    PlayerList players;
    auto count = std::min(limit, clients_.size());
    if (!count)
        return players;

    // Match the universe's ascending connection IDs without changing the hash
    // index used by chat routing. Only the selected names need owning copies.
    using Entry = std::pair<ConnectionId, std::reference_wrapper<ClientInfo const>>;
    SmallVector<Entry, 32> sessions;
    sessions.reserve(clients_.size());
    for (auto const& [id, client] : clients_)
        sessions.emplace_back(id, *client);
    if (count == sessions.size())
        std::ranges::sort(sessions, {}, &Entry::first);
    else
        std::ranges::partial_sort(sessions, sessions.begin() + count, {}, &Entry::first);
    players.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        auto const& client = sessions[i].second.get();
        players.emplace_back(client.nick, client.created);
    }
    return players;
}

List<ConnectionId> ChatProcessor::clients() const {
    auto guard = lock_();
    return clients_.keys();
}

bool ChatProcessor::has_client(ConnectionId clientId) const {
    auto guard = lock_();
    return clients_.contains(clientId);
}

void ChatProcessor::reset() {
    std::list<PendingCommand> retired;
    auto guard = lock_();
    clients_.clear();
    nicks_.clear();
    channels_.clear();
    // Release callback captures only after the processor is in its reset state.
    retired.swap(commandPromises_);
}

std::optional<ConnectionId> ChatProcessor::find_nick(String const& nick) const {
    if (nick == SERVER_NICK)
        return SERVER_CONNECTION_ID;
    auto guard = lock_();
    return nicks_.maybe(nick);
}

std::expected<String, StarException> ChatProcessor::connection_nick(ConnectionId clientId) const {
    if (clientId == SERVER_CONNECTION_ID)
        return SERVER_NICK;
    auto guard = lock_();
    auto client = clients_.get(clientId);
    if (!client)
        return std::unexpected(std::move(client.error()));
    return client->get()->nick;
}

std::expected<String, StarException> ChatProcessor::renick(ConnectionId clientId,
                                                           String const& nick) {
    auto guard = lock_();
    return renick_locked_(clientId, nick);
}

std::expected<String, StarException> ChatProcessor::renick_locked_(ConnectionId clientId,
                                                                   String const& nick) {
    auto client = clients_.get(clientId);
    if (!client)
        return std::unexpected(std::move(client.error()));
    auto& current = client->get()->nick;
    if (current == nick)
        return current;
    auto available = unique_nick_(nick, clientId);
    if (available != current) {
        nicks_.try_emplace(available, clientId);
        nicks_.remove(current);
        current = std::move(available);
    }
    return current;
}

bool ChatProcessor::join_channel(ConnectionId clientId, String const& channelName) {
    auto guard = lock_();
    auto client = clients_.find(clientId);
    return client != clients_.end() &&
           join_channel_locked_(clientId, *client->second, channelName.utf8());
}

bool ChatProcessor::join_channel_locked_(ConnectionId clientId, ClientInfo& client,
                                         std::string_view channelName) {
    auto channel = channels_.find(channelName);
    if (channel != channels_.end() && channel->second.contains(clientId))
        return false;

    client.channels.reserve(client.channels.size() + 1);
    if (channel == channels_.end())
        channel = channels_.try_emplace(String(channelName), Set<ConnectionId>{clientId}).first;
    else
        channel->second.add(clientId);
    client.channels.emplace_back(*channel);
    return true;
}

bool ChatProcessor::leave_channel(ConnectionId clientId, String const& channelName) {
    auto guard = lock_();
    auto client = clients_.find(clientId);
    if (client == clients_.end())
        return false;
    auto& subscriptions = client->second->channels;
    auto found = std::ranges::find_if(subscriptions, [&](auto channel) {
        return channel.get().first == channelName;
    });
    if (found == subscriptions.end())
        return false;
    auto& channel = found->get();
    subscriptions.erase(found);
    remove_channel_member_(clientId, channel);
    return true;
}

void ChatProcessor::remove_channel_member_(ConnectionId clientId, Channel& channel) {
    channel.second.remove(clientId);
    if (channel.second.empty())
        channels_.remove(channel.first);
}

void ChatProcessor::reconcile_channels(ConnectionId clientId, std::string_view worldChannel,
                                       std::optional<std::string_view> partyChannel) {
    auto guard = lock_();
    auto position = clients_.find(clientId);
    if (position == clients_.end())
        return;
    auto& client = *position->second;
    auto& subscriptions = client.channels;
    bool hasParty = false;
    for (std::size_t i = 0; i < subscriptions.size();) {
        auto& channel = subscriptions[i].get();
        bool isParty = partyChannel && channel.first == *partyChannel;
        if (isParty || channel.first == worldChannel) {
            hasParty |= isParty;
            ++i;
        } else {
            // Order is immaterial; fill the hole without moving the remaining list.
            auto last = subscriptions.end() - 1;
            subscriptions[i] = *last;
            subscriptions.erase(last);
            remove_channel_member_(clientId, channel);
        }
    }
    if (partyChannel && !hasParty)
        join_channel_locked_(clientId, client, *partyChannel);
}

StringList ChatProcessor::client_channels(ConnectionId clientId) const {
    auto guard = lock_();
    StringList channels;
    if (auto client = clients_.find(clientId); client != clients_.end()) {
        auto const& subscriptions = client->second->channels;
        channels.reserve(subscriptions.size());
        for (auto channel : subscriptions)
            channels.push_back(channel.get().first);
    }
    return channels;
}

StringList ChatProcessor::active_channels() const {
    auto guard = lock_();
    return channels_.keys();
}

std::expected<void, StarException> ChatProcessor::broadcast(ConnectionId source, String const& text,
                                                            JsonObject data) {
    auto guard = lock_();
    return send_locked_(guard, Audience::All, source, {}, {MessageContext::Broadcast}, text,
                        std::move(data));
}

std::expected<void, StarException> ChatProcessor::message(ConnectionId source,
                                                          MessageContext::Mode mode,
                                                          String const& channelName,
                                                          String const& text, JsonObject data) {
    auto guard = lock_();
    return send_locked_(guard, Audience::Channel, source, {}, {mode, channelName}, text,
                        std::move(data));
}

std::expected<void, StarException> ChatProcessor::whisper(ConnectionId source, ConnectionId target,
                                                          String const& text, JsonObject data) {
    auto guard = lock_();
    return send_locked_(guard, Audience::Whisper, source, target, {MessageContext::Whisper}, text,
                        std::move(data));
}

std::expected<void, StarException>
ChatProcessor::send_locked_(std::unique_lock<std::recursive_mutex>& guard, Audience audience,
                            ConnectionId source, ConnectionId target, MessageContext context,
                            String const& text, JsonObject data) {
    auto sender = source == SERVER_CONNECTION_ID ? clients_.end() : clients_.find(source);
    if (source != SERVER_CONNECTION_ID && sender == clients_.end())
        return std::unexpected(StarException(Star::format("Unknown chat sender {}", source)));
    auto receiver = audience == Audience::Whisper ? clients_.find(target) : clients_.end();
    if (audience == Audience::Whisper && receiver == clients_.end())
        return std::unexpected(StarException(Star::format("Unknown whisper recipient {}", target)));

    // Preserve the original whole-message UTF-8 check, but classify the ASCII
    // slash prefixes and slice the already validated bytes without rescanning.
    if (auto length = text.size(); !length)
        return std::unexpected(std::move(length.error()));
    auto bytes = chat_text(text.utf8());
    if (!bytes) {
        std::weak_ptr<ClientInfo> recipient;
        if (sender != clients_.end())
            recipient = sender->second;
        return handle_command_(guard, source, std::move(recipient),
                               String(std::string_view(text.utf8()).substr(1)));
    }
    ChatReceivedMessage
        received{std::move(context),
                 source,
                 sender == clients_.end() ? String(SERVER_NICK) : sender->second->nick,
                 String(*bytes),
                 {},
                 std::move(data)};
    if (audience == Audience::Whisper) {
        // A whisper to oneself still has both the outgoing echo and the receipt.
        if (sender != clients_.end())
            sender->second->pendingMessages.push_back(received);
        receiver->second->pendingMessages.push_back(std::move(received));
    } else if (audience == Audience::All) {
        for (auto it = clients_.begin(); it != clients_.end();) {
            auto& inbox = it->second->pendingMessages;
            if (++it == clients_.end())
                inbox.push_back(std::move(received));
            else
                inbox.push_back(received);
        }
    } else if (auto channel = channels_.find_ref(received.context.channelName)) {
        auto const& members = channel->get();
        for (auto it = members.begin(); it != members.end();) {
            auto& inbox = clients_.find(*it)->second->pendingMessages;
            if (++it == members.end())
                inbox.push_back(std::move(received));
            else
                inbox.push_back(received);
        }
    }
    return {};
}

std::expected<void, StarException> ChatProcessor::admin_broadcast(String const& text) {
    return broadcast(SERVER_CONNECTION_ID, text, {});
}

std::expected<void, StarException> ChatProcessor::admin_message(MessageContext::Mode mode,
                                                                String const& channelName,
                                                                String const& text) {
    return message(SERVER_CONNECTION_ID, mode, channelName, text, {});
}

std::expected<void, StarException> ChatProcessor::admin_whisper(ConnectionId target,
                                                                String const& text) {
    return whisper(SERVER_CONNECTION_ID, target, text, {});
}

std::expected<List<ChatReceivedMessage>, StarException>
ChatProcessor::pull_pending_messages(ConnectionId clientId) {
    auto guard = lock_();
    if (auto client = clients_.find_ref(clientId))
        return std::exchange(client->get()->pendingMessages, {});
    return List<ChatReceivedMessage>{};
}

String ChatProcessor::unknown_command(String const& command) {
    return Star::format("Unknown command '/{}'. Type /help for a list of available commands.",
                        command);
}

void ChatProcessor::set_command_handler(CommandHandler handler) {
    auto next = handler ? std::make_shared<InstalledHandler>(std::move(handler)) : nullptr;
    std::shared_ptr<InstalledHandler> retired;
    auto guard = lock_();
    retired = std::exchange(commandHandler_, std::move(next));
}

void ChatProcessor::clear_command_handler() {
    set_command_handler({});
}

std::expected<void, StarException>
ChatProcessor::handle_command_(std::unique_lock<std::recursive_mutex>& guard, ConnectionId source,
                               std::weak_ptr<ClientInfo> recipient, String commandLine) {
    auto command = commandLine.extract();
    if (!command)
        return std::unexpected(std::move(command.error()));
    String response;
    if (*command == "nick") {
        auto trimmed = commandLine.trim();
        if (!trimmed)
            return std::unexpected(std::move(trimmed.error()));
        auto nick = renick_locked_(source, *trimmed);
        if (!nick)
            return std::unexpected(std::move(nick.error()));
        response = Star::format("Nick changed to {}", *nick);
    } else if (*command == "w") {
        auto target = commandLine.extract();
        if (!target)
            return std::unexpected(std::move(target.error()));
        if (auto id = nicks_.maybe(*target)) {
            auto trimmed = commandLine.trim();
            if (!trimmed)
                return std::unexpected(std::move(trimmed.error()));
            return send_locked_(guard, Audience::Whisper, source, *id, {MessageContext::Whisper},
                                *trimmed, {});
        }
        response = Star::format("No such nick {}", *target);
    } else if (auto handler = commandHandler_) {
        // Pin the installed callable, not a copy of its mutable captures. It can
        // replace itself, disconnect its caller, and synchronously route messages.
        // Login takes the client registry before the chat lock. A command can
        // query that registry, so never keep the chat lock across its callback.
        guard.unlock();
        auto result = [&] {
            std::lock_guard invocation(handler->mutex);
            return handler->invoke(source, std::move(*command), std::move(commandLine));
        }();
        lock_with_diagnostics(guard);
        if (!result)
            return std::unexpected(std::move(result.error()));
        if (std::holds_alternative<RpcPromise<String>>(*result)) {
            if (!recipient.expired())
                commandPromises_.push_back(
                    {std::move(recipient), std::get<RpcPromise<String>>(std::move(*result))});
            return {};
        }
        response = std::get<String>(std::move(*result));
    } else {
        response = unknown_command(*command);
    }
    if (!response.empty()) {
        if (auto client = recipient.lock())
            client->pendingMessages.push_back({{MessageContext::CommandResult},
                                               SERVER_CONNECTION_ID,
                                               SERVER_NICK,
                                               std::move(response)});
        else if (source == SERVER_CONNECTION_ID)
            return std::unexpected(StarException("Server has no chat inbox for command results"));
    }
    return {};
}

std::expected<void, StarException> ChatProcessor::update_promises() {
    std::list<PendingCommand> retired;
    auto guard = lock_();
    if (commandPromises_.empty() || polling_)
        return {};

    // Polling may invoke a lazy transform that mutates clients, queues another
    // command, or calls update_promises again. Isolate this batch in O(1);
    // unfinished entries stay before newly enqueued ones for the next tick.
    std::list<PendingCommand> batch;
    batch.swap(commandPromises_);
    polling_ = true;
    auto restore = make_scope_exit([&] {
        commandPromises_.splice(commandPromises_.begin(), batch);
        polling_ = false;
    });
    for (auto it = batch.begin(); it != batch.end();) {
        auto entry = it++;
        if (!entry->recipient.expired()) {
            // A lazy command can query the server registry, which takes the
            // chat lock on login. Neither polling nor dropping its captures
            // may hold that lock.
            guard.unlock();
            auto status = entry->promise.status();
            lock_with_diagnostics(guard);
            if (status && *status == RpcPromiseStatus::Pending)
                continue;
            // A hook can abandon its own session even when it returns a diagnostic.
            // A terminal outcome is immutable; extracting it won't run another hook.
            if (auto client = entry->recipient.lock()) {
                if (!status)
                    return std::unexpected(std::move(status.error()));
                bool success = *status == RpcPromiseStatus::Succeeded;
                auto result = success ? entry->promise.result() : entry->promise.error();
                if (!result)
                    return std::unexpected(std::move(result.error()));
                if (!*result)
                    return std::unexpected(RpcPromiseException("Completed command has no outcome"));
                auto response =
                    success ? std::move(**result) : String(Star::format("Error: {}", **result));
                if (!response.empty())
                    client->pendingMessages.push_back({{MessageContext::CommandResult},
                                                       SERVER_CONNECTION_ID,
                                                       SERVER_NICK,
                                                       std::move(response)});
            }
        }
        retired.splice(retired.end(), batch, entry);
    }
    return {};
}

}  // namespace Star
