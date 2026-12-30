module;
import std;
import star.list;
import star.json;

import star.rect;
import star.vector;
import star.net_compatibility;
import star.game_types;
import star.format;

import star.data_stream;
import star.net_element_group;
import star.net_element_top;
import star.byte_array;
import star.net_element_basic_fields;

namespace Star {
class EntityMap;
class Root;

// Class to aid in network synchronization of client state such as viewing area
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
    void set_client_presence_entities(List<EntityId> entities);

    // All areas of the server monitored by the client, using current entity bounds.
    List<RectI> monitoring_regions(EntityMap const& entityMap) const;

    [[nodiscard]]
    std::expected<ByteArray, StarException> write_delta();
    [[nodiscard]]
    std::expected<void, StarException> read_delta(ByteArray const& delta);

    void set_net_compatibility_rules(NetCompatibilityRules netCompatibilityRules);
    NetCompatibilityRules net_compatibility_rules() const;

    void reset_for_world_change();
private:
    friend class WorldClient;

    [[nodiscard]] static std::expected<Json, StarException> load_client_config_(Root& root);
    [[nodiscard]] static std::expected<std::shared_ptr<WorldClientState>, StarException>
    create_from_config_(Json const& clientConfig);

    WorldClientState();

    // Reuse the existing field codecs, but only publish after the entire group read succeeds.
    template <typename Field>
    class StagedField final : public Field {
        using Value = std::remove_cvref_t<decltype(std::declval<Field const&>().get())>;
    public:
        [[nodiscard]] std::expected<void, StarException>
        net_load(DataStream& ds, NetCompatibilityRules rules) override {
            if (!this->check_with_rules(rules))
                return {};
            return this->read_data(ds, pending_.emplace());
        }

        [[nodiscard]] std::expected<void, StarException>
        read_net_delta(DataStream& ds, float, NetCompatibilityRules rules) override {
            return net_load(ds, rules);
        }

        Value candidate() const
        requires std::integral<Value>
        {
            return pending_.value_or(this->get());
        }

        void finish_read(bool publish) {
            if (pending_) {
                // Even an equal received value belongs to the receiver's current version.
                if (publish)
                    this->push(std::move(*pending_));
                pending_.reset();
            }
        }
    private:
        std::optional<Value> pending_;
    };

    auto fields_() {
        // Registration order fixes both the full record layout and the delta field indices.
        return std::tie(windowXMin_, windowYMin_, windowWidth_, windowHeight_, playerId_,
                        clientPresenceEntities_);
    }

    int windowMonitoringBorder_;
    int presenceEntityMonitoringBorder_;

    StagedField<NetElementInt> windowXMin_;
    StagedField<NetElementInt> windowYMin_;
    StagedField<NetElementInt> windowWidth_;
    StagedField<NetElementInt> windowHeight_;
    StagedField<NetElementInt> playerId_;
    StagedField<NetElementData<List<EntityId>>> clientPresenceEntities_;

    NetElementTop<NetElementGroup> netGroup_;
    std::uint64_t netVersion_{0};

    NetCompatibilityRules netCompatibilityRules_;
};

}  // namespace Star

export module star.world_client_state;

export namespace Star {
using ::Star::WorldClientState;
}
