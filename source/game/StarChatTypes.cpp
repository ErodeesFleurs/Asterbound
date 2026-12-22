import star.format;
import std;
import star.string;
import star.data_stream;
import star.bi_map;
import star.json;
import star.game_types;
import star.chat_types;

namespace Star {

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, MessageContext& context) {
    MessageContext decoded;
    auto result = ds >> decoded.mode >> decoded.channelName;
    if (!result)
        return result;
    context = std::move(decoded);
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, MessageContext const& context) {
    return ds << context.mode << context.channelName;
}

std::expected<ConnectionId, StarException> chat_connection_id(Json const& json,
                                                              ConnectionId fallback) {
    auto value = json.get<double>("fromConnection", fallback);
    if (!value)
        return std::unexpected(std::move(value.error()));

    // Classify the encoding before any float-to-int conversion. In a fast-math
    // build a floating comparison can treat a subnormal as zero.
    static_assert(std::numeric_limits<double>::is_iec559);
    auto bits = std::bit_cast<std::uint64_t>(*value);
    if ((bits << 1) == 0)
        return 0;  // Both signed zeros.
    constexpr auto MAXIMUM = static_cast<double>(std::numeric_limits<ConnectionId>::max());
    if (bits >= std::bit_cast<std::uint64_t>(1.0) &&
        bits <= std::bit_cast<std::uint64_t>(MAXIMUM)) {
        // Exponent 0..15: the low 52 - exponent significand bits must all be zero.
        auto fractionalBits = 52 - ((bits >> 52) - 1023);
        if ((bits & ((std::uint64_t{1} << fractionalBits) - 1)) == 0)
            return static_cast<ConnectionId>(*value);
    }
    return std::unexpected(JsonException("fromConnection must be an integer between 0 and 65535"));
}

std::expected<ChatReceivedMessage, StarException> ChatReceivedMessage::create(Json const& json) {
    ChatReceivedMessage message;
    auto context = json.get("context");
    if (!context)
        return std::unexpected(std::move(context.error()));
    auto modeName = context->get<String>("mode");
    if (!modeName)
        return std::unexpected(std::move(modeName.error()));
    auto mode = enum_value<MESSAGE_CONTEXT_MODE_NAMES>(*modeName);
    if (!mode)
        return std::unexpected(std::move(mode.error()));
    auto channel = context->get<String>("channelName", "");
    if (!channel)
        return std::unexpected(std::move(channel.error()));
    message.context = {*mode, std::move(*channel)};
    auto from = chat_connection_id(json, SERVER_CONNECTION_ID);
    if (!from)
        return std::unexpected(std::move(from.error()));
    message.fromConnection = *from;
    auto nick = json.get<String>("fromNick", "");
    if (!nick)
        return std::unexpected(std::move(nick.error()));
    message.fromNick = std::move(*nick);
    auto portrait = json.get<String>("portrait", "");
    if (!portrait)
        return std::unexpected(std::move(portrait.error()));
    message.portrait = std::move(*portrait);
    auto text = json.get<String>("text", "");
    if (!text)
        return std::unexpected(std::move(text.error()));
    message.text = std::move(*text);
    auto data = json.get<JsonObject>("data", JsonObject());
    if (!data)
        return std::unexpected(std::move(data.error()));
    message.data = std::move(*data);
    return message;
}

std::expected<Json, StarException> ChatReceivedMessage::to_json() const {
    auto mode = enum_name<MESSAGE_CONTEXT_MODE_NAMES>(context.mode);
    if (!mode)
        return std::unexpected(std::move(mode.error()));
    return Json(
        JsonObject{{"context",
                    JsonObject{{"mode", *mode},
                               {"channelName",
                                context.channelName.empty() ? Json() : Json(context.channelName)}}},
                   {"fromConnection", fromConnection},
                   {"fromNick", fromNick.empty() ? Json() : fromNick},
                   {"portrait", portrait.empty() ? Json() : portrait},
                   {"text", text},
                   {"data", data}});
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, ChatReceivedMessage& message) {
    ChatReceivedMessage decoded;
    auto result = ds >> decoded.context >> decoded.fromConnection >> decoded.fromNick >>
                  decoded.portrait >> decoded.text;
    if (!result)
        return result;
    if (ds.stream_compatibility_version() >= 5) {
        result = ds >> decoded.data;
        if (!result)
            return result;
    }
    message = std::move(decoded);
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, ChatReceivedMessage const& message) {
    auto result = ds << message.context << message.fromConnection << message.fromNick
                     << message.portrait << message.text;
    if (!result || ds.stream_compatibility_version() < 5)
        return result;
    return ds << message.data;
}

}  // namespace Star
