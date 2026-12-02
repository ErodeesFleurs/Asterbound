import star.format;
import std;
import star.string;
import star.list;
import star.json;
import star.strong_typedef;
import star.data_stream;
import star.id_map;
import star.status_types;
import star.math_common;

import star.stat_set;

namespace Star {

std::expected<void, StarException> StatSet::add_stat(String stat_name, float base_value) {
    auto [entry, inserted] = m_base_stats.try_emplace(std::move(stat_name), base_value);
    if (!inserted)
        return std::unexpected(
            StatusException::format("Added duplicate stat named '{}' in StatSet", entry->first));
    if (m_stat_modifier_groups.empty() && m_resources.empty())
        m_effective_stats.try_emplace(entry->first, base_value, base_value);
    else
        recompute();
    return {};
}

std::expected<void, StarException> StatSet::remove_stat(String const& stat_name) {
    if (!m_base_stats.remove(stat_name))
        return std::unexpected(
            StatusException::format("No such base stat '{}' in StatSet", stat_name));
    recompute();
    return {};
}

StringList StatSet::base_stat_names() const {
    return m_base_stats.keys();
}

bool StatSet::is_base_stat(String const& stat_name) const {
    return m_base_stats.contains(stat_name);
}

std::expected<float, StarException> StatSet::stat_base_value(String const& stat_name) const {
    if (auto stat = m_base_stats.find_ref(stat_name))
        return stat->get();
    return std::unexpected(StatusException::format("No such base stat '{}' in StatSet", stat_name));
}

std::expected<void, StarException> StatSet::set_stat_base_value(String const& stat_name,
                                                                float value) {
    if (auto stat = m_base_stats.find_ref(stat_name)) {
        if (stat->get() != value) {
            stat->get() = value;
            recompute();
        }
        return {};
    }
    return std::unexpected(StatusException::format("No such base stat '{}' in StatSet", stat_name));
}

std::expected<StatModifierGroupId, StarException>
StatSet::add_stat_modifier_group(List<StatModifier> modifiers) {
    bool empty = modifiers.empty();
    auto id = m_stat_modifier_groups.emplace(std::move(modifiers));
    if (!id)
        return std::unexpected(std::move(id.error()));
    if (!empty)
        recompute();
    return *id;
}

List<StatModifierGroupId> StatSet::stat_modifier_group_ids() const {
    return m_stat_modifier_groups.keys();
}

std::expected<List<StatModifier>, StarException>
StatSet::stat_modifier_group(StatModifierGroupId group_id) const {
    auto group = m_stat_modifier_groups.get(group_id);
    if (!group)
        return std::unexpected(std::move(group.error()));
    return group->get();
}

std::expected<void, StarException> StatSet::add_stat_modifier_group(StatModifierGroupId group_id,
                                                                    List<StatModifier> modifiers) {
    bool empty = modifiers.empty();
    auto added = m_stat_modifier_groups.try_emplace(group_id, std::move(modifiers));
    if (!added)
        return std::unexpected(std::move(added.error()));
    if (!empty)
        recompute();
    return {};
}

bool StatSet::remove_stat_modifier_group(StatModifierGroupId group_id) {
    auto removed = m_stat_modifier_groups.try_extract_value(group_id);
    if (!removed)
        return false;
    if (!removed->empty())
        recompute();
    return true;
}

void StatSet::clear_stat_modifiers() {
    if (!m_stat_modifier_groups.empty()) {
        m_stat_modifier_groups.clear();
        recompute();
    }
}

StatModifierGroupMap const& StatSet::all_stat_modifier_groups() const {
    return m_stat_modifier_groups;
}

void StatSet::set_all_stat_modifier_groups(StatModifierGroupMap map) {
    if (m_stat_modifier_groups != map) {
        m_stat_modifier_groups = std::move(map);
        recompute();
    }
}

StringList StatSet::effective_stat_names() const {
    return m_effective_stats.keys();
}

bool StatSet::is_effective_stat(String const& stat_name) const {
    return m_effective_stats.contains(stat_name);
}

float StatSet::stat_effective_value(String const& stat_name) const {
    if (auto stat = m_effective_stats.find_ref(stat_name))
        return stat->get().value;
    return 0.0f;
}

std::expected<void, StarException> StatSet::add_resource(String resource_name, ResourceStat max,
                                                         ResourceStat delta) {
    auto [entry, inserted] =
        m_resources.try_emplace(std::move(resource_name), std::move(max), std::move(delta));
    if (!inserted)
        return std::unexpected(
            StatusException::format("Added duplicate resource named '{}' in StatSet",
                                    entry->first));
    refresh_resource(entry->second);
    return {};
}

std::expected<void, StarException> StatSet::remove_resource(String const& resource_name) {
    if (!m_resources.remove(resource_name))
        return std::unexpected(
            StatusException::format("No such resource named '{}' in StatSet", resource_name));
    return {};
}

StringList StatSet::resource_names() const {
    return m_resources.keys();
}

std::expected<StatSet::ResourceStat, StarException>
StatSet::resource_max(String const& resource_name) const {
    auto resource = get_resource(resource_name);
    if (!resource)
        return std::unexpected(std::move(resource.error()));
    return resource->get().max;
}

std::expected<StatSet::ResourceStat, StarException>
StatSet::resource_delta(String const& resource_name) const {
    auto resource = get_resource(resource_name);
    if (!resource)
        return std::unexpected(std::move(resource.error()));
    return resource->get().delta;
}

bool StatSet::is_resource(String const& resource_name) const {
    return m_resources.contains(resource_name);
}

float StatSet::resource_value(String const& resource_name) const {
    if (auto r = m_resources.find_ref(resource_name))
        return r->get().value;
    return 0.0f;
}

std::expected<float, StarException> StatSet::set_resource_value(String const& resource_name,
                                                                float value) {
    auto resource = get_resource(resource_name);
    if (!resource)
        return std::unexpected(std::move(resource.error()));
    return resource->get().set_value(value);
}

std::expected<float, StarException> StatSet::modify_resource_value(String const& resource_name,
                                                                   float amount) {
    auto resource = get_resource(resource_name);
    if (!resource)
        return std::unexpected(std::move(resource.error()));
    return resource->get().set_value(resource->get().value + amount);
}

float StatSet::give_resource_value(String const& resource_name, float amount) {
    if (auto r = m_resources.find_ref(resource_name)) {
        float previous_value = r->get().value;
        r->get().set_value(previous_value + amount);
        return r->get().value - previous_value;
    }
    return 0;
}

std::expected<bool, StarException> StatSet::consume_resource_value(String const& resource_name,
                                                                   float amount) {
    return consume_resource_value(resource_name, amount, false);
}

std::expected<bool, StarException> StatSet::over_consume_resource_value(String const& resource_name,
                                                                        float amount) {
    return consume_resource_value(resource_name, amount, true);
}

std::expected<bool, StarException> StatSet::resource_locked(String const& resource_name) const {
    auto resource = get_resource(resource_name);
    if (!resource)
        return std::unexpected(std::move(resource.error()));
    return resource->get().locked;
}

std::expected<void, StarException> StatSet::set_resource_locked(String const& resource_name,
                                                                bool locked) {
    auto resource = get_resource(resource_name);
    if (!resource)
        return std::unexpected(std::move(resource.error()));
    resource->get().locked = locked;
    return {};
}

std::expected<std::optional<float>, StarException>
StatSet::resource_max_value(String const& resource_name) const {
    auto resource = get_resource(resource_name);
    if (!resource)
        return std::unexpected(std::move(resource.error()));
    return resource->get().max_value;
}

std::expected<std::optional<float>, StarException>
StatSet::resource_percentage(String const& resource_name) const {
    auto resource = get_resource(resource_name);
    if (!resource)
        return std::unexpected(std::move(resource.error()));
    auto const& max_value = resource->get().max_value;
    if (!max_value)
        return std::nullopt;
    return *max_value == 0.0f ? 0.0f : resource->get().value / *max_value;
}

std::expected<float, StarException> StatSet::set_resource_percentage(String const& resource_name,
                                                                     float percentage) {
    auto resource = get_resource(resource_name);
    if (!resource)
        return std::unexpected(std::move(resource.error()));
    if (!resource->get().max_value)
        return std::unexpected(
            StatusException::
                format("setResourcePercentage called on resource '{}' which has no maximum",
                       resource_name));
    return resource->get().set_value(percentage * *resource->get().max_value);
}

std::expected<float, StarException> StatSet::modify_resource_percentage(String const& resource_name,
                                                                        float percentage) {
    auto resource = get_resource(resource_name);
    if (!resource)
        return std::unexpected(std::move(resource.error()));
    if (!resource->get().max_value)
        return std::unexpected(
            StatusException::
                format("modifyResourcePercentage called on resource '{}' which has no maximum",
                       resource_name));
    return resource->get().set_value(resource->get().value +
                                     percentage * *resource->get().max_value);
}

void StatSet::advance_resources(float dt) {
    if (dt == 0.0f)
        return;
    for (auto&& [name, resource] : m_resources)
        resource.set_value(resource.value + resource.regen_rate * dt);
}

void StatSet::recompute() {
    // Drop stats supplied only by modifiers that may no longer be present.
    m_effective_stats.clear();
    for (auto const& [name, value] : m_base_stats)
        m_effective_stats.try_emplace(name, value, value);

    // Preserve group and list order. Base multipliers are relative to the
    // original base value; effective multipliers stack on the combined result.
    bool has_effective_multiplier = false;
    for (auto const& [id, modifiers] : m_stat_modifier_groups) {
        for (auto const& modifier : modifiers) {
            if (std::holds_alternative<StatBaseMultiplier>(modifier)) {
                auto const& multiplier = std::get<StatBaseMultiplier>(modifier);
                auto& stat = m_effective_stats[multiplier.stat_name];
                stat.value += (multiplier.base_multiplier - 1.0f) * stat.base_value;
            } else if (std::holds_alternative<StatValueModifier>(modifier)) {
                auto const& addition = std::get<StatValueModifier>(modifier);
                m_effective_stats[addition.stat_name].value += addition.value;
            } else if (std::holds_alternative<StatEffectiveMultiplier>(modifier)) {
                has_effective_multiplier = true;
            }
        }
    }

    if (has_effective_multiplier) {
        for (auto const& [id, modifiers] : m_stat_modifier_groups) {
            for (auto const& modifier : modifiers) {
                if (std::holds_alternative<StatEffectiveMultiplier>(modifier)) {
                    auto const& multiplier = std::get<StatEffectiveMultiplier>(modifier);
                    m_effective_stats[multiplier.stat_name].value *=
                        multiplier.effective_multiplier;
                }
            }
        }
    }

    for (auto&& [name, resource] : m_resources)
        refresh_resource(resource);
}

std::optional<float> StatSet::resolve_resource_stat(ResourceStat const& stat) const {
    if (std::holds_alternative<String>(stat))
        return stat_effective_value(std::get<String>(stat));
    if (std::holds_alternative<float>(stat))
        return std::get<float>(stat);
    return std::nullopt;
}

void StatSet::refresh_resource(Resource& resource) const {
    auto new_max = resolve_resource_stat(resource.max);
    if (new_max && *new_max < 0.0f)
        new_max = 0.0f;
    if (new_max != resource.max_value) {
        if (new_max && *new_max > 0.0f && resource.max_value && *resource.max_value > 0.0f) {
            // Round ordinary ratios to float as before. Extreme ratios must not
            // overflow or lose their significant bits before multiplying the value.
            double ratio = static_cast<double>(*new_max) / *resource.max_value;
            if (ratio >= std::numeric_limits<float>::min() &&
                ratio <= std::numeric_limits<float>::max() &&
                *new_max != std::numeric_limits<float>::max())
                resource.value *= static_cast<float>(ratio);
            else
                resource.value = static_cast<float>(resource.value * ratio);
        }
        resource.max_value = new_max;
        if (new_max)
            resource.set_value(resource.value);
    }
    resource.regen_rate = resolve_resource_stat(resource.delta).value_or(0.0f);
}

float StatSet::Resource::set_value(float v) {
    if (max_value)
        value = clamp(v, 0.0f, *max_value);
    else
        value = std::max(v, 0.0f);
    return value;
}

std::expected<std::reference_wrapper<StatSet::Resource const>, StarException>
StatSet::get_resource(String const& resource_name) const {
    if (auto r = m_resources.find_ref(resource_name))
        return *r;
    return std::unexpected(
        StatusException::format("No such resource '{}' in StatSet", resource_name));
}

std::expected<std::reference_wrapper<StatSet::Resource>, StarException>
StatSet::get_resource(String const& resource_name) {
    if (auto r = m_resources.find_ref(resource_name))
        return *r;
    return std::unexpected(
        StatusException::format("No such resource '{}' in StatSet", resource_name));
}

std::expected<bool, StarException> StatSet::consume_resource_value(String const& resource_name,
                                                                   float amount,
                                                                   bool allow_over_consume) {
    if (amount < 0.0f)
        return std::unexpected(
            StatusException::format("StatSet, consumeResource called with negative amount '{}' {}",
                                    resource_name, amount));

    if (auto r = m_resources.find_ref(resource_name)) {
        if (r->get().locked)
            return false;

        if (r->get().value >= amount) {
            r->get().set_value(r->get().value - amount);
            return true;
        } else if (r->get().value > 0.0f && allow_over_consume) {
            r->get().set_value(0.0f);
            return true;
        }
    }
    return false;
}

}  // namespace Star
