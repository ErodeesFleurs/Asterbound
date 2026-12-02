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
    float stat(String const& stat_name) const;
    // Returns true if the stat is strictly greater than zero
    bool stat_positive(String const& stat_name) const;

    StringList resource_names() const;
    bool is_resource(String const& resource_name) const;
    float resource(String const& resource_name) const;
    // Returns true if the resource is strictly greater than zero
    bool resource_positive(String const& resource_name) const;

    // The callback receives each resource's borrowed name, value, and lock.
    template <typename Callback>
    requires std::invocable<Callback&, String const&, float, bool>
    void for_each_resource(Callback&& callback) const {
        m_stats.for_each_resource(std::forward<Callback>(callback));
    }

    [[nodiscard]] std::expected<void, StarException> set_resource(String const& resource_name,
                                                                  float value);
    [[nodiscard]] std::expected<void, StarException> modify_resource(String const& resource_name,
                                                                     float amount);

    float give_resource(String const& resource_name, float amount);

    [[nodiscard]] std::expected<bool, StarException> consume_resource(String const& resource_name,
                                                                      float amount);
    [[nodiscard]] std::expected<bool, StarException>
    over_consume_resource(String const& resource_name, float amount);

    [[nodiscard]] std::expected<bool, StarException>
    resource_locked(String const& resource_name) const;
    [[nodiscard]] std::expected<void, StarException>
    set_resource_locked(String const& resource_name, bool locked);

    // Resetting a resource also clears any locked states
    [[nodiscard]] std::expected<void, StarException> reset_resource(String const& resource_name);
    [[nodiscard]] std::expected<void, StarException> reset_all_resources();

    [[nodiscard]] std::expected<std::optional<float>, StarException>
    resource_max(String const& resource_name) const;
    [[nodiscard]] std::expected<std::optional<float>, StarException>
    resource_percentage(String const& resource_name) const;
    [[nodiscard]] std::expected<float, StarException>
    set_resource_percentage(String const& resource_name, float resource_percentage);
    [[nodiscard]] std::expected<float, StarException>
    modify_resource_percentage(String const& resource_name, float resource_percentage);

    [[nodiscard]] std::expected<StatModifierGroupId, StarException>
    add_stat_modifier_group(List<StatModifier> modifiers = {});
    template <stat_modifier_list Modifiers = List<StatModifier>>
    [[nodiscard]] std::expected<void, StarException>
    set_stat_modifier_group(StatModifierGroupId group_id, Modifiers&& modifiers) {
        auto changed =
            m_stats.set_stat_modifier_group(group_id, std::forward<Modifiers>(modifiers));
        if (!changed)
            return std::unexpected(std::move(changed.error()));
        if (*changed)
            m_stat_modifiers_dirty = true;
        return {};
    }
    void remove_stat_modifier_group(StatModifierGroupId modifier_group_id);
    void clear_stat_modifiers();

    void tick_master(float dt);
private:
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

    using ResourceBindings = StableStringMap<ResourceBinding>;

    static std::expected<ResourceDefault, StarException> read_resource_default(Json const& config,
                                                                               bool has_maximum);
    std::expected<void, StarException> apply_resource_default(String const& resource_name,
                                                              ResourceDefault const& initial);
    std::expected<void, StarException> reset_bound_resource(String const& resource_name,
                                                            ResourceBinding const& binding);

    [[nodiscard]] std::expected<void, StarException> net_elements_need_load(bool full) override;
    [[nodiscard]] std::expected<void, StarException> net_elements_need_store() override;

    StatSet m_stats;
    NetElementMap<StatModifierGroupId, List<StatModifier>> m_stat_modifiers_net_state;
    // Clearing this marks the mirror current, not any peer's send version.
    bool m_stat_modifiers_dirty = false;
    ResourceBindings m_resource_bindings;
};

}  // namespace Star

export module star.stat_collection;

export namespace Star {
using ::Star::StatCollection;
}
