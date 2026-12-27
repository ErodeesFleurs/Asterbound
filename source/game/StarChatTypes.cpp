import star.format;
import std;
import star.string;
import star.data_stream;
import star.json;
import star.json_schema;
import star.map;
import star.game_types;
import star.chat_types;

namespace Star {

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, MessageContext& context) {
    MessageContext decoded;
    if (auto result = ds >> decoded.mode >> decoded.channelName; !result)
        return result;
    context = std::move(decoded);
    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, MessageContext const& context) {
    return ds << context.mode << context.channelName;
}

namespace {
std::expected<ConnectionId, StarException> checked_connection_id(double const& value) {
    // Classify the encoding before any float-to-int conversion. In a fast-math
    // build a floating comparison can treat a subnormal as zero.
    static_assert(std::numeric_limits<double>::is_iec559);
    auto bits = std::bit_cast<std::uint64_t>(value);
    if ((bits << 1) == 0)
        return 0;  // Both signed zeros.
    constexpr auto MAXIMUM = static_cast<double>(std::numeric_limits<ConnectionId>::max());
    if (bits >= std::bit_cast<std::uint64_t>(1.0) &&
        bits <= std::bit_cast<std::uint64_t>(MAXIMUM)) {
        // Exponent 0..15: the low 52 - exponent significand bits must all be zero.
        auto fractionalBits = 52 - ((bits >> 52) - 1023);
        if ((bits & ((std::uint64_t{1} << fractionalBits) - 1)) == 0)
            return static_cast<ConnectionId>(value);
    }
    return std::unexpected(JsonException("fromConnection must be an integer between 0 and 65535"));
}

using namespace json_fields;
constexpr auto NULLABLE_TEXT = converted(json_decode<String>, [](String const& text) {
    return text.empty() ? Json() : Json(text);
});
constexpr auto CONTEXT_SCHEMA = json_schema(
    required("mode", &MessageContext::mode, enum_codec<MESSAGE_CONTEXT_MODE_NAMES>()),
    defaulted("channelName", &MessageContext::channelName, {}, NULLABLE_TEXT));

std::expected<MessageContext, StarException> read_context(Json const& json) {
    MessageContext context;
    if (auto result = CONTEXT_SCHEMA.read_into(json, context); !result)
        return std::unexpected(std::move(result.error()));
    return context;
}

constexpr auto RECEIVED_MESSAGE_SCHEMA = json_schema(
    required("context", &ChatReceivedMessage::context,
             converted(read_context, [](MessageContext const& context) {
                 return CONTEXT_SCHEMA.encode(context);
             })),
    defaulted("fromConnection", &ChatReceivedMessage::fromConnection, SERVER_CONNECTION_ID,
              converted([](Json const& value) {
                  return value.as<double>().and_then(checked_connection_id);
              }, [](ConnectionId id) { return Json(id); })),
    defaulted("fromNick", &ChatReceivedMessage::fromNick, {}, NULLABLE_TEXT),
    defaulted("portrait", &ChatReceivedMessage::portrait, {}, NULLABLE_TEXT),
    defaulted("text", &ChatReceivedMessage::text),
    defaulted("data", &ChatReceivedMessage::data));
}  // namespace

std::expected<ConnectionId, StarException> chat_connection_id(Json const& json,
                                                              ConnectionId fallback) {
    return json.get<double>("fromConnection", fallback).and_then(checked_connection_id);
}

std::expected<ChatReceivedMessage, StarException> ChatReceivedMessage::create(Json const& json) {
    ChatReceivedMessage message;
    if (auto result = RECEIVED_MESSAGE_SCHEMA.read_into(json, message); !result)
        return std::unexpected(std::move(result.error()));
    return message;
}

std::expected<Json, StarException> ChatReceivedMessage::to_json() const {
    return RECEIVED_MESSAGE_SCHEMA.encode(*this);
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
