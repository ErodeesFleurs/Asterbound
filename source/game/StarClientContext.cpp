import std;
import star.algorithm;
import star.byte_array;
import star.celestial_coordinate;
import star.client_context;
import star.context_net_state;
import star.damage_types;
import star.data_stream;
import star.data_stream_devices;
import star.format;
import star.game_types;
import star.json_rpc;
import star.logging;
import star.net_compatibility;
import star.player_types;
import star.string;
import star.uuid;
import star.warping;
import star.world_storage;

namespace Star {

namespace {

// All subframes borrow the packet. Validate the length against the actual
// remaining input before advancing or allocating storage for a decoded value.
std::expected<std::span<char const>, StarException> read_frame(DataStreamReader& stream) {
    auto size = stream.read_vlq_u();
    if (!size)
        return std::unexpected(std::move(size.error()));
    auto pos = stream.pos();
    if (!pos)
        return std::unexpected(std::move(pos.error()));
    auto rest = stream.span().subspan(*pos);
    if (*size > rest.size())
        return std::unexpected(DataStreamException("Truncated client context frame"));
    auto frame = rest.first(static_cast<std::size_t>(*size));
    if (auto advanced = stream.seek(*pos + frame.size()); !advanced)
        return std::unexpected(std::move(advanced.error()));
    return frame;
}

std::expected<void, StarException> require_end(DataStreamReader& stream) {
    auto end = stream.at_end();
    if (!end)
        return std::unexpected(std::move(end.error()));
    if (!*end)
        return std::unexpected(DataStreamException("Trailing bytes in client context update"));
    return {};
}

std::expected<void, StarException> read_chunks(std::span<char const> frame, WorldChunks& chunks) {
    DataStreamReader stream(frame);
    if (auto decoded =
            stream.read_map_container(chunks,
                                      [&](DataStream&, ByteArray& key,
                                          std::optional<ByteArray>& value)
                                          -> std::expected<void, StarException> {
                                          auto keyBytes = read_frame(stream);
                                          if (!keyBytes)
                                              return std::unexpected(std::move(keyBytes.error()));
                                          auto present = stream.read<bool>();
                                          if (!present)
                                              return std::unexpected(std::move(present.error()));
                                          if (*present) {
                                              auto bytes = read_frame(stream);
                                              if (!bytes)
                                                  return std::unexpected(std::move(bytes.error()));
                                              value.emplace(*bytes);
                                          }
                                          key = ByteArray(*keyBytes);
                                          return {};
                                      });
        !decoded)
        return decoded;
    return require_end(stream);
}

void merge_chunks(WorldChunks& pending, WorldChunks&& decoded) {
    if (decoded.empty())
        return;
    if (pending.empty()) {
        pending = std::move(decoded);
        return;
    }
    for (auto&& [key, value] : decoded)
        pending.insert_or_assign(key, std::move(value));
}

}  // namespace

ClientContext::ClientContext(ConstructionKey, Logger& logger, Uuid serverUuid, Uuid playerUuid,
                             ConnectionId connectionId, NetCompatibilityRules rules)
    : serverUuid_(std::move(serverUuid)),
      playerUuid_(std::move(playerUuid)),
      connectionId_(connectionId),
      netCompatibilityRules_(rules),
      rpc_(std::make_shared<JsonRpc>(logger)) {}

std::expected<std::shared_ptr<ClientContext>, StarException>
ClientContext::create(Logger& logger, Uuid serverUuid, Uuid playerUuid, ConnectionId connectionId,
                      NetCompatibilityRules rules) {
    auto context = std::make_shared<ClientContext>(ConstructionKey{}, logger, std::move(serverUuid),
                                                   std::move(playerUuid), connectionId, rules);
    if (auto initialized = context->stagedState_.initialize(); !initialized)
        return std::unexpected(std::move(initialized.error()));
    return context;
}

Uuid ClientContext::server_uuid() const {
    return serverUuid_;
}
Uuid ClientContext::player_uuid() const {
    return playerUuid_;
}
ConnectionId ClientContext::connection_id() const {
    return connectionId_;
}
NetCompatibilityRules ClientContext::net_compatibility_rules() const {
    return netCompatibilityRules_;
}

CelestialCoordinate ClientContext::ship_coordinate() const {
    return netState_.shipCoordinate.get();
}
std::optional<std::pair<WarpAction, WarpMode>> ClientContext::orbit_warp_action() const {
    return netState_.orbitWarpAction.get();
}
WorldId ClientContext::player_world_id() const {
    return netState_.playerWorldId.get();
}
bool ClientContext::is_admin() const {
    return netState_.isAdmin.get();
}
EntityDamageTeam ClientContext::team() const {
    return netState_.team.get();
}
ShipUpgrades const& ClientContext::ship_upgrades() const {
    return netState_.shipUpgrades.get();
}
unsigned ClientContext::ship_level() const {
    return ship_upgrades().shipLevel;
}
bool ClientContext::has_ship_capability(String const& capability) const {
    return ship_upgrades().capabilities.contains(capability);
}
std::shared_ptr<JsonRpcInterface> ClientContext::rpc_interface() const {
    return rpc_;
}

WorldChunks const& ClientContext::pending_ship_updates() const {
    return pendingShipUpdates_;
}
StringMap<WorldChunks> const& ClientContext::pending_custom_world_updates() const {
    return pendingCustomWorldUpdates_;
}
void ClientContext::acknowledge_ship_updates() {
    pendingShipUpdates_.clear();
}
void ClientContext::acknowledge_custom_world_updates(String const& world) {
    pendingCustomWorldUpdates_.erase(world);
}

std::expected<void, StarException> ClientContext::read_update(std::span<char const> data) {
    if (data.empty())
        return {};
    if (dispatchingRpc_)
        return std::unexpected(
            DataStreamException("Cannot apply another context update from its RPC callback"));
    DataStreamReader stream(data);
    stream.set_stream_compatibility_version(netCompatibilityRules_);
    auto rpcFrame = read_frame(stream);
    if (!rpcFrame)
        return std::unexpected(std::move(rpcFrame.error()));
    auto shipFrame = read_frame(stream);
    if (!shipFrame)
        return std::unexpected(std::move(shipFrame.error()));
    WorldChunks shipUpdates;
    if (!shipFrame->empty()) {
        if (auto decoded = read_chunks(*shipFrame, shipUpdates); !decoded)
            return decoded;
    }

    StringMap<WorldChunks> customUpdates;
    if (netCompatibilityRules_.version() >= 15) {
        if (auto decoded =
                stream.read_map_container(customUpdates,
                                          [&](DataStream&, String& name, WorldChunks& chunks)
                                              -> std::expected<void, StarException> {
                                              auto worldName = read_frame(stream);
                                              if (!worldName)
                                                  return std::unexpected(
                                                      std::move(worldName.error()));
                                              auto frame = read_frame(stream);
                                              if (!frame)
                                                  return std::unexpected(std::move(frame.error()));
                                              name = String(std::string_view(*worldName));
                                              return read_chunks(*frame, chunks);
                                          });
            !decoded)
            return decoded;
    }

    auto netFrame = read_frame(stream);
    if (!netFrame)
        return std::unexpected(std::move(netFrame.error()));
    if (auto end = require_end(stream); !end)
        return end;
    if (!netFrame->empty()) {
        if (auto staged = stagedState_.stage_update(*netFrame, netCompatibilityRules_); !staged)
            return staged;
    }

    // Do not dispatch even the first RPC until all frame boundaries, actual
    // chunks and net fields are known good. RPC side effects cannot be undone.
    if (!rpcFrame->empty()) {
        dispatchingRpc_ = true;
        auto finished = make_scope_exit([this] { dispatchingRpc_ = false; });
        if (auto received = rpc_->receive(*rpcFrame); !received)
            return received;
    }
    if (!netFrame->empty())
        stagedState_.publish_to(netState_);
    merge_chunks(pendingShipUpdates_, std::move(shipUpdates));
    if (pendingCustomWorldUpdates_.empty()) {
        pendingCustomWorldUpdates_ = std::move(customUpdates);
    } else {
        for (auto&& [name, chunks] : customUpdates)
            merge_chunks(pendingCustomWorldUpdates_[name], std::move(chunks));
    }
    return {};
}

std::expected<ByteArray, StarException> ClientContext::write_update() {
    return rpc_->send();
}

}  // namespace Star
