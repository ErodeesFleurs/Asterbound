module;
import std;
import star.byte_array;
import star.celestial_coordinate;
import star.context_net_state;
import star.damage_types;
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

class ClientContext {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    [[nodiscard]] static std::expected<std::shared_ptr<ClientContext>, StarException>
    create(Logger& logger, Uuid serverUuid, Uuid playerUuid, ConnectionId connectionId,
           NetCompatibilityRules rules);
    ClientContext(ConstructionKey, Logger& logger, Uuid serverUuid, Uuid playerUuid,
                  ConnectionId connectionId, NetCompatibilityRules rules);

    Uuid server_uuid() const;
    // The original player owns the saved ship, even after swapping characters.
    Uuid player_uuid() const;
    ConnectionId connection_id() const;
    NetCompatibilityRules net_compatibility_rules() const;

    // Workers must see both counts from the same server update.
    struct PlayerCount {
        std::uint16_t players = 1;
        std::uint16_t maxPlayers = 1;
    };
    PlayerCount player_count() const {
        return playerCount_.load(std::memory_order_relaxed);
    }
    void set_player_count(PlayerCount count) {
        playerCount_.store(count, std::memory_order_relaxed);
    }

    CelestialCoordinate ship_coordinate() const;
    std::optional<std::pair<WarpAction, WarpMode>> orbit_warp_action() const;
    WorldId player_world_id() const;
    bool is_admin() const;
    EntityDamageTeam team() const;
    ShipUpgrades const& ship_upgrades() const;
    unsigned ship_level() const;
    bool has_ship_capability(String const& capability) const;
    std::shared_ptr<JsonRpcInterface> rpc_interface() const;

    // Updates remain pending until the caller finishes writing the corresponding file.
    WorldChunks const& pending_ship_updates() const;
    StringMap<WorldChunks> const& pending_custom_world_updates() const;
    void acknowledge_ship_updates();
    void acknowledge_custom_world_updates(String const& world);

    [[nodiscard]] std::expected<void, StarException> read_update(std::span<char const> data);
    [[nodiscard]] std::expected<ByteArray, StarException> write_update();
private:
    Uuid serverUuid_;
    Uuid playerUuid_;
    ConnectionId connectionId_;
    NetCompatibilityRules netCompatibilityRules_;
    std::atomic<PlayerCount> playerCount_{PlayerCount{}};
    std::shared_ptr<JsonRpc> rpc_;
    bool dispatchingRpc_ = false;
    ContextNetState netState_;
    ContextNetState stagedState_;
    WorldChunks pendingShipUpdates_;
    StringMap<WorldChunks> pendingCustomWorldUpdates_;
};

}  // namespace Star

export module star.client_context;

export namespace Star {
using ::Star::ClientContext;
}
