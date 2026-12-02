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

namespace Star {

template <typename T>
concept stat_modifier_list = std::same_as<std::remove_cvref_t<T>, List<StatModifier>> &&
                             std::assignable_from<List<StatModifier>&, T&&>;

// Manages a collection of Stats and Resources.
//
// Stats are named floating point values of any base value, with an arbitrary
// number of "stat modifiers" attached to them.  Stat modifiers can be added
// and removed in groups, and they can either raise or lower stats by a
// constant value or a percentage of the stat value without any other
// percentage modifications applied.  The effective stat value is always the
// value with all mods applied.  If a modifier is created for a stat that does
// not exist, there will be an effective stat value for the modified stat, but
// NO base stat.  If the modifier is a base percentage modifier, it will have
// no effect because it is assumed that base stats that do not exist are zero.
//
// Resources are also named floating point values, but are in a different
// namespaced and are intended to be used as values that change regularly.
// They are always >= 0.0f, and optionally have a maximum value based on a
// given value or stat.  In addition to a max value, they can also have a
// "delta" value or stat, which automatically adds or removes that delta to the
// resource every second.
//
// If a resource has a maximum value, then rather than trying to keep the
// *value* of the resource constant, this class will instead attempt to keep
// the *percentage* of the resource constant across stat changes.  For example,
// if "health" is a stat with a max of 100, and the current health value is 50,
// and the max health stat is changed to 200 through any means, the health
// value will automatically update to 100.
class StatSet {
public:
    using ResourceStat = std::variant<std::monostate, String, float>;

    [[nodiscard]] std::expected<void, StarException> add_stat(String stat_name,
                                                              float base_value = 0.0f);
    [[nodiscard]] std::expected<void, StarException> remove_stat(String const& stat_name);

    // Only lists base stats added with add_stat, not stats that come only from
    // modifiers
    StringList base_stat_names() const;
    bool is_base_stat(String const& stat_name) const;

    // Reports a missing base stat.
    [[nodiscard]] std::expected<float, StarException>
    stat_base_value(String const& stat_name) const;
    [[nodiscard]] std::expected<void, StarException> set_stat_base_value(String const& stat_name,
                                                                         float value);

    List<StatModifierGroupId> stat_modifier_group_ids() const;
    [[nodiscard]] std::expected<List<StatModifier>, StarException>
    stat_modifier_group(StatModifierGroupId group_id) const;

    [[nodiscard]] std::expected<StatModifierGroupId, StarException>
    add_stat_modifier_group(List<StatModifier> modifiers = {});
    [[nodiscard]] std::expected<void, StarException>
    add_stat_modifier_group(StatModifierGroupId group_id, List<StatModifier> modifiers);
    template <stat_modifier_list Modifiers = List<StatModifier>>
    [[nodiscard]] std::expected<bool, StarException>
    set_stat_modifier_group(StatModifierGroupId group_id, Modifiers&& modifiers) {
        auto group = m_stat_modifier_groups.get(group_id);
        if (!group)
            return std::unexpected(std::move(group.error()));
        if (group->get() == modifiers)
            return false;
        group->get() = std::forward<Modifiers>(modifiers);
        recompute();
        return true;
    }
    bool remove_stat_modifier_group(StatModifierGroupId group_id);
    void clear_stat_modifiers();

    StatModifierGroupMap const& all_stat_modifier_groups() const;
    void set_all_stat_modifier_groups(StatModifierGroupMap map);

    StringList effective_stat_names() const;

    // Does this stat exist either from the base stats or the modifiers
    bool is_effective_stat(String const& stat_name) const;

    // Returns either the base stat value, the modified stat value, or zero.
    // This supports stats that come only from modifiers and have no base value.
    float stat_effective_value(String const& stat_name) const;

    [[nodiscard]] std::expected<void, StarException>
    add_resource(String resource_name, ResourceStat max = {}, ResourceStat delta = {});
    [[nodiscard]] std::expected<void, StarException> remove_resource(String const& resource_name);

    [[nodiscard]] std::expected<ResourceStat, StarException>
    resource_max(String const& resource_name) const;
    [[nodiscard]] std::expected<ResourceStat, StarException>
    resource_delta(String const& resource_name) const;

    StringList resource_names() const;
    bool is_resource(String const& resource_name) const;

    // Visits resources in storage order. The callback must not invalidate the traversal.
    template <typename Visitor>
    requires std::invocable<Visitor&, String const&, float, bool>
    void for_each_resource(Visitor&& visitor) const {
        for (auto const& [name, resource] : m_resources)
            std::invoke(visitor, name, float{resource.value}, bool{resource.locked});
    }

    // Returns either the resource value, or zero for a missing resource.
    float resource_value(String const& resource_name) const;

    [[nodiscard]] std::expected<float, StarException>
    set_resource_value(String const& resource_name, float value);
    [[nodiscard]] std::expected<float, StarException>
    modify_resource_value(String const& resource_name, float amount);

    // Similar to consume_resource_value, will add the given amount to a resource if
    // it exists. Returns the amount by which the resource was actually increased.
    float give_resource_value(String const& resource_name, float amount);

    // If a resource exists and has at least the given amount available, and the
    // resource is not locked, then subtracts this amount from the resource and
    // returns true. Otherwise, does nothing and returns false. A negative amount
    // is an error; a missing resource is an ordinary false outcome.
    [[nodiscard]] std::expected<bool, StarException>
    consume_resource_value(String const& resource_name, float amount);

    // Also consumes a positive remaining balance smaller than the requested amount.
    // As above, consuming zero succeeds on an existing unlocked resource, even if empty.
    [[nodiscard]] std::expected<bool, StarException>
    over_consume_resource_value(String const& resource_name, float amount);

    // A locked resource cannot be consumed in any way.
    [[nodiscard]] std::expected<bool, StarException>
    resource_locked(String const& resource_name) const;
    [[nodiscard]] std::expected<void, StarException>
    set_resource_locked(String const& resource_name, bool locked);

    // A resource without a maximum has no percentage; a zero maximum gives zero.
    [[nodiscard]] std::expected<std::optional<float>, StarException>
    resource_max_value(String const& resource_name) const;
    [[nodiscard]] std::expected<std::optional<float>, StarException>
    resource_percentage(String const& resource_name) const;
    [[nodiscard]] std::expected<float, StarException>
    set_resource_percentage(String const& resource_name, float percentage);
    [[nodiscard]] std::expected<float, StarException>
    modify_resource_percentage(String const& resource_name, float percentage);

    // Stat mutations eagerly refresh effective values and resource bounds/rates.
    void advance_resources(float dt);
private:
    struct EffectiveStat {
        float base_value = 0.0f;
        float value = 0.0f;
    };

    struct Resource {
        ResourceStat max;
        ResourceStat delta;
        bool locked = false;
        float value = 0.0f;
        std::optional<float> max_value = {};
        float regen_rate = 0.0f;

        // Clamps to [0, max_value], or only at zero if there is no maximum.
        float set_value(float v);
    };

    [[nodiscard]] std::expected<std::reference_wrapper<Resource const>, StarException>
    get_resource(String const& resource_name) const;
    [[nodiscard]] std::expected<std::reference_wrapper<Resource>, StarException>
    get_resource(String const& resource_name);

    [[nodiscard]] std::expected<bool, StarException>
    consume_resource_value(String const& resource_name, float amount, bool allow_over_consume);

    void recompute();
    void refresh_resource(Resource& resource) const;
    std::optional<float> resolve_resource_stat(ResourceStat const& stat) const;

    StringMap<float> m_base_stats;
    StringMap<EffectiveStat> m_effective_stats;
    StatModifierGroupMap m_stat_modifier_groups;
    StringMap<Resource> m_resources;
};

}  // namespace Star

export module star.stat_set;

export namespace Star {
using ::Star::stat_modifier_list;
using ::Star::StatSet;
}  // namespace Star
