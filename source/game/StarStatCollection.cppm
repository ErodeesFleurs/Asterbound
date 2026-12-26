module;

import star.format;
import std;
import star.string;
import star.list;
import star.json;
import star.strong_typedef;
import star.data_stream;
import star.id_map;
import star.status_types;

import star.stat_set;
import star.simulation_batches;

import star.net_element_basic_fields;
import star.net_element_float_fields;
import star.net_element_containers;
import star.net_element_sync_group;

namespace Star {

// Extension of StatSet that can easily be set up from config, and is network
// capable.
class StatCollection : public NetElementSyncGroup {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    explicit StatCollection(ConstructionKey) {}
    [[nodiscard]] static std::expected<std::shared_ptr<StatCollection>, StarException>
    create(Json const& config);

    StringList stat_names() const;
    float stat(String const& statName) const;
    // Returns true if the stat is strictly greater than zero
    bool stat_positive(String const& statName) const;
    bool invulnerable() const {
        return stats_.invulnerable_;
    }

    StringList resource_names() const;
    bool is_resource(String const& resourceName) const;
    float resource(String const& resourceName) const;
    // Bind once after configuration. Lua and replication mutate these same rows.
    enum class ActorResource { Health, Energy, Food };
    float actor_resource(ActorResource resource) const;
    // Returns true if the resource is strictly greater than zero
    bool resource_positive(String const& resourceName) const;

    // The callback receives each resource's borrowed name, value, and lock.
    template <typename Callback>
    requires std::invocable<Callback&, String const&, float, bool>
    void for_each_resource(Callback&& callback) const {
        stats_.for_each_resource(std::forward<Callback>(callback));
    }

    [[nodiscard]] std::expected<void, StarException> set_resource(String const& resourceName,
                                                                  float value);
    [[nodiscard]] std::expected<void, StarException> modify_resource(String const& resourceName,
                                                                     float amount);

    float give_resource(String const& resourceName, float amount);

    [[nodiscard]] std::expected<bool, StarException> consume_resource(String const& resourceName,
                                                                      float amount);
    [[nodiscard]] std::expected<bool, StarException>
    over_consume_resource(String const& resourceName, float amount);

    [[nodiscard]] std::expected<bool, StarException>
    resource_locked(String const& resourceName) const;
    [[nodiscard]] std::expected<void, StarException> set_resource_locked(String const& resourceName,
                                                                         bool locked);

    // Resetting a resource also clears any locked states
    [[nodiscard]] std::expected<void, StarException> reset_resource(String const& resourceName);
    [[nodiscard]] std::expected<void, StarException> reset_all_resources();

    [[nodiscard]] std::expected<std::optional<float>, StarException>
    resource_max(String const& resourceName) const;
    [[nodiscard]] std::expected<std::optional<float>, StarException>
    resource_percentage(String const& resourceName) const;
    [[nodiscard]] std::expected<float, StarException>
    set_resource_percentage(String const& resourceName, float resourcePercentage);
    [[nodiscard]] std::expected<float, StarException>
    modify_resource_percentage(String const& resourceName, float resourcePercentage);

    [[nodiscard]] std::expected<StatModifierGroupId, StarException>
    add_stat_modifier_group(List<StatModifier> modifiers = {}, SimulationBatches const& batches = {});
    template <stat_modifier_list Modifiers = List<StatModifier>>
    [[nodiscard]] std::expected<void, StarException>
    set_stat_modifier_group(StatModifierGroupId groupId, Modifiers&& modifiers,
                            SimulationBatches const& batches = {}) {
        auto changed =
            stats_.set_stat_modifier_group(groupId, std::forward<Modifiers>(modifiers), batches);
        if (!changed)
            return std::unexpected(std::move(changed.error()));
        if (*changed)
            modifiers_changed_();
        return {};
    }
    void remove_stat_modifier_group(StatModifierGroupId modifierGroupId);
    void clear_stat_modifiers();

    // Independent of network publication: a delta write must not put a
    // still-pending immunity or blocking-stat check back to sleep.
    std::uint64_t modifier_revision() const noexcept {
        return modifierRevision_;
    }
    void tick_master(float dt);
private:
    void modifiers_changed_() {
        statModifiersDirty_ = true;
        ++modifierRevision_;
    }
    struct AbsoluteResourceValue {
        float value;
    };

    struct ResourceMaximumFraction {
        float fraction;
    };

    // Keep the unclamped configured default; only the current value and lock
    // are registered with the network group.
    using ResourceDefault = std::variant<AbsoluteResourceValue, ResourceMaximumFraction>;

    struct ResourceBinding {
        explicit ResourceBinding(ResourceDefault const& initial) : initial(initial) {}

        ResourceDefault initial;
        NetElementFloat value;
        NetElementBool locked;
    };

    using ResourceBindings = std::vector<ResourceBinding>;

    static std::expected<ResourceDefault, StarException> read_resource_default_(Json const& config,
                                                                                bool hasMaximum);
    std::expected<void, StarException> apply_resource_default_(String const& resourceName,
                                                               ResourceDefault const& initial);
    std::expected<void, StarException> reset_bound_resource_(String const& resourceName,
                                                             ResourceBinding const& binding);

    [[nodiscard]] std::expected<void, StarException> net_elements_need_load(bool full) override;
    [[nodiscard]] std::expected<void, StarException> net_elements_need_store() override;

    StatSet stats_;
    NetElementMap<StatModifierGroupId, List<StatModifier>> statModifiersNetState_;
    // Clearing this marks the mirror current, not any peer's send version.
    bool statModifiersDirty_ = false;
    std::uint64_t modifierRevision_ = 1;
    ResourceBindings resourceBindings_;
    std::array<std::size_t, 3> actorRows_{std::dynamic_extent, std::dynamic_extent,
                                          std::dynamic_extent};
};

}  // namespace Star

export module star.stat_collection;

export namespace Star {
using ::Star::StatCollection;
}
