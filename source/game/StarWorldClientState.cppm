module;
import std;
import star.list;
import star.json;

import star.rect;
import star.vector;
import star.net_compatibility;
import star.game_types;
import star.format;

import star.byte_array;
import star.net_element_basic_fields;
import star.net_element_system;

namespace Star {
class Root;

// Class to aid in network syncronization of client state such as viewing area
// and player entity id.
class WorldClientState {
public:
    [[nodiscard]]
    static std::expected<std::shared_ptr<WorldClientState>, StarException> create(Root& root);
    WorldClientState(WorldClientState const&) = delete;
    WorldClientState& operator=(WorldClientState const&) = delete;
    WorldClientState(WorldClientState&&) = delete;
    WorldClientState& operator=(WorldClientState&&) = delete;

    // Actual area of the client visible screen (rounded to nearest block)
    RectI window() const;
    void set_window(RectI const& window);

    // Shortcut to find the window center of the client.
    Vec2F window_center() const;

    // Entity of the unique main Player for this client
    EntityId player_id() const;
    void set_player(EntityId playerId);

    // Entities that should contribute to the monitoring regions of the client.
    List<EntityId> const& client_presence_entities() const;
    void set_client_presence_entities(List<EntityId> entities);

    // All areas of the server monitored by the client, takes a function to
    // resolve an entity id to its bound box.
    List<RectI>
    monitoring_regions(std::function<std::optional<RectI>(EntityId)> entityBounds) const;

    [[nodiscard]]
    std::expected<ByteArray, StarException> write_delta();
    [[nodiscard]]
    std::expected<void, StarException> read_delta(ByteArray const& delta);

    void set_net_compatibility_rules(NetCompatibilityRules netCompatibilityRules);
    NetCompatibilityRules net_compatibility_rules() const;

    void reset();
private:
    friend class WorldClient;

    [[nodiscard]] static std::expected<Json, StarException> load_client_config_(Root& root);
    [[nodiscard]] static std::expected<std::shared_ptr<WorldClientState>, StarException>
    create_from_config_(Json const& clientConfig);

    WorldClientState();

    int windowMonitoringBorder_;
    int presenceEntityMonitoringBorder_;

    NetElementTopGroup netGroup_;
    std::uint64_t netVersion_;

    NetElementInt windowXMin_;
    NetElementInt windowYMin_;
    NetElementInt windowWidth_;
    NetElementInt windowHeight_;

    NetElementInt playerId_;
    NetElementData<List<EntityId>> clientPresenceEntities_;

    NetCompatibilityRules netCompatibilityRules_;
};

}  // namespace Star

export module star.world_client_state;

export namespace Star {
using ::Star::WorldClientState;
}
