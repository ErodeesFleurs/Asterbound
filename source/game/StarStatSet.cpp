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

std::expected<void, StarException> StatSet::add_stat(String statName, float baseValue) {
    auto [entry, inserted] = baseStats_.try_emplace(std::move(statName), baseValue);
    if (!inserted)
        return std::unexpected(
            StatusException::format("Added duplicate stat named '{}' in StatSet", entry->first));
    if (statModifierGroups_.empty() && resources_.empty())
        effectiveStats_.try_emplace(entry->first, baseValue, baseValue);
    else
        recompute_();
    return {};
}

std::expected<void, StarException> StatSet::remove_stat(String const& statName) {
    if (!baseStats_.remove(statName))
        return std::unexpected(
            StatusException::format("No such base stat '{}' in StatSet", statName));
    recompute_();
    return {};
}

StringList StatSet::base_stat_names() const {
    return baseStats_.keys();
}

bool StatSet::is_base_stat(String const& statName) const {
    return baseStats_.contains(statName);
}

std::expected<float, StarException> StatSet::stat_base_value(String const& statName) const {
    if (auto stat = baseStats_.find_ref(statName))
        return stat->get();
    return std::unexpected(StatusException::format("No such base stat '{}' in StatSet", statName));
}

std::expected<void, StarException> StatSet::set_stat_base_value(String const& statName,
                                                                float value) {
    if (auto stat = baseStats_.find_ref(statName)) {
        if (stat->get() != value) {
            stat->get() = value;
            recompute_();
        }
        return {};
    }
    return std::unexpected(StatusException::format("No such base stat '{}' in StatSet", statName));
}

std::expected<StatModifierGroupId, StarException>
StatSet::add_stat_modifier_group(List<StatModifier> modifiers) {
    bool empty = modifiers.empty();
    auto id = statModifierGroups_.emplace(std::move(modifiers));
    if (!id)
        return std::unexpected(std::move(id.error()));
    if (!empty)
        recompute_();
    return *id;
}

List<StatModifierGroupId> StatSet::stat_modifier_group_ids() const {
    return statModifierGroups_.keys();
}

std::expected<List<StatModifier>, StarException>
StatSet::stat_modifier_group(StatModifierGroupId groupId) const {
    auto group = statModifierGroups_.get(groupId);
    if (!group)
        return std::unexpected(std::move(group.error()));
    return group->get();
}

std::expected<void, StarException> StatSet::add_stat_modifier_group(StatModifierGroupId groupId,
                                                                    List<StatModifier> modifiers) {
    bool empty = modifiers.empty();
    auto added = statModifierGroups_.try_emplace(groupId, std::move(modifiers));
    if (!added)
        return std::unexpected(std::move(added.error()));
    if (!empty)
        recompute_();
    return {};
}

bool StatSet::remove_stat_modifier_group(StatModifierGroupId groupId) {
    auto removed = statModifierGroups_.try_extract_value(groupId);
    if (!removed)
        return false;
    if (!removed->empty())
        recompute_();
    return true;
}

void StatSet::clear_stat_modifiers() {
    if (!statModifierGroups_.empty()) {
        statModifierGroups_.clear();
        recompute_();
    }
}

StatModifierGroupMap const& StatSet::all_stat_modifier_groups() const {
    return statModifierGroups_;
}

void StatSet::set_all_stat_modifier_groups(StatModifierGroupMap map) {
    if (statModifierGroups_ != map) {
        statModifierGroups_ = std::move(map);
        recompute_();
    }
}

StringList StatSet::effective_stat_names() const {
    return effectiveStats_.keys();
}

bool StatSet::is_effective_stat(String const& statName) const {
    return effectiveStats_.contains(statName);
}

float StatSet::stat_effective_value(String const& statName) const {
    if (auto stat = effectiveStats_.find_ref(statName))
        return stat->get().value;
    return 0.0f;
}

std::expected<void, StarException> StatSet::add_resource(String resourceName, ResourceStat max,
                                                         ResourceStat delta) {
    auto [entry, inserted] =
        resources_.try_emplace(std::move(resourceName), std::move(max), std::move(delta));
    if (!inserted)
        return std::unexpected(
            StatusException::format("Added duplicate resource named '{}' in StatSet",
                                    entry->first));
    refresh_resource_(entry->second);
    return {};
}

std::expected<void, StarException> StatSet::remove_resource(String const& resourceName) {
    if (!resources_.remove(resourceName))
        return std::unexpected(
            StatusException::format("No such resource named '{}' in StatSet", resourceName));
    return {};
}

StringList StatSet::resource_names() const {
    return resources_.keys();
}

std::expected<StatSet::ResourceStat, StarException>
StatSet::resource_max(String const& resourceName) const {
    auto resource = get_resource_(resourceName);
    if (!resource)
        return std::unexpected(std::move(resource.error()));
    return resource->get().max;
}

std::expected<StatSet::ResourceStat, StarException>
StatSet::resource_delta(String const& resourceName) const {
    auto resource = get_resource_(resourceName);
    if (!resource)
        return std::unexpected(std::move(resource.error()));
    return resource->get().delta;
}

bool StatSet::is_resource(String const& resourceName) const {
    return resources_.contains(resourceName);
}

float StatSet::resource_value(String const& resourceName) const {
    if (auto r = resources_.find_ref(resourceName))
        return r->get().value;
    return 0.0f;
}

std::expected<float, StarException> StatSet::set_resource_value(String const& resourceName,
                                                                float value) {
    auto resource = get_resource_(resourceName);
    if (!resource)
        return std::unexpected(std::move(resource.error()));
    return resource->get().set_value(value);
}

std::expected<float, StarException> StatSet::modify_resource_value(String const& resourceName,
                                                                   float amount) {
    auto resource = get_resource_(resourceName);
    if (!resource)
        return std::unexpected(std::move(resource.error()));
    return resource->get().set_value(resource->get().value + amount);
}

float StatSet::give_resource_value(String const& resourceName, float amount) {
    if (auto r = resources_.find_ref(resourceName)) {
        float previousValue = r->get().value;
        r->get().set_value(previousValue + amount);
        return r->get().value - previousValue;
    }
    return 0;
}

std::expected<bool, StarException> StatSet::consume_resource_value(String const& resourceName,
                                                                   float amount) {
    return consume_resource_value_(resourceName, amount, false);
}

std::expected<bool, StarException> StatSet::over_consume_resource_value(String const& resourceName,
                                                                        float amount) {
    return consume_resource_value_(resourceName, amount, true);
}

std::expected<bool, StarException> StatSet::resource_locked(String const& resourceName) const {
    auto resource = get_resource_(resourceName);
    if (!resource)
        return std::unexpected(std::move(resource.error()));
    return resource->get().locked;
}

std::expected<void, StarException> StatSet::set_resource_locked(String const& resourceName,
                                                                bool locked) {
    auto resource = get_resource_(resourceName);
    if (!resource)
        return std::unexpected(std::move(resource.error()));
    resource->get().locked = locked;
    return {};
}

std::expected<std::optional<float>, StarException>
StatSet::resource_max_value(String const& resourceName) const {
    auto resource = get_resource_(resourceName);
    if (!resource)
        return std::unexpected(std::move(resource.error()));
    return resource->get().maxValue;
}

std::expected<std::optional<float>, StarException>
StatSet::resource_percentage(String const& resourceName) const {
    auto resource = get_resource_(resourceName);
    if (!resource)
        return std::unexpected(std::move(resource.error()));
    auto const& maxValue = resource->get().maxValue;
    if (!maxValue)
        return std::nullopt;
    return *maxValue == 0.0f ? 0.0f : resource->get().value / *maxValue;
}

std::expected<float, StarException> StatSet::set_resource_percentage(String const& resourceName,
                                                                     float percentage) {
    auto resource = get_resource_(resourceName);
    if (!resource)
        return std::unexpected(std::move(resource.error()));
    if (!resource->get().maxValue)
        return std::unexpected(
            StatusException::
                format("setResourcePercentage called on resource '{}' which has no maximum",
                       resourceName));
    return resource->get().set_value(percentage * *resource->get().maxValue);
}

std::expected<float, StarException> StatSet::modify_resource_percentage(String const& resourceName,
                                                                        float percentage) {
    auto resource = get_resource_(resourceName);
    if (!resource)
        return std::unexpected(std::move(resource.error()));
    if (!resource->get().maxValue)
        return std::unexpected(
            StatusException::
                format("modifyResourcePercentage called on resource '{}' which has no maximum",
                       resourceName));
    return resource->get().set_value(resource->get().value +
                                     percentage * *resource->get().maxValue);
}

void StatSet::advance_resources(float dt) {
    if (dt == 0.0f)
        return;
    for (auto&& [name, resource] : resources_)
        resource.set_value(resource.value + resource.regenRate * dt);
}

void StatSet::recompute_() {
    // Drop stats supplied only by modifiers that may no longer be present.
    effectiveStats_.clear();
    for (auto const& [name, value] : baseStats_)
        effectiveStats_.try_emplace(name, value, value);

    // Preserve group and list order. Base multipliers are relative to the
    // original base value; effective multipliers stack on the combined result.
    bool hasEffectiveMultiplier = false;
    for (auto const& [id, modifiers] : statModifierGroups_) {
        for (auto const& modifier : modifiers) {
            if (std::holds_alternative<StatBaseMultiplier>(modifier)) {
                auto const& multiplier = std::get<StatBaseMultiplier>(modifier);
                auto& stat = effectiveStats_[multiplier.statName];
                stat.value += (multiplier.baseMultiplier - 1.0f) * stat.baseValue;
            } else if (std::holds_alternative<StatValueModifier>(modifier)) {
                auto const& addition = std::get<StatValueModifier>(modifier);
                effectiveStats_[addition.statName].value += addition.value;
            } else if (std::holds_alternative<StatEffectiveMultiplier>(modifier)) {
                hasEffectiveMultiplier = true;
            }
        }
    }

    if (hasEffectiveMultiplier) {
        for (auto const& [id, modifiers] : statModifierGroups_) {
            for (auto const& modifier : modifiers) {
                if (std::holds_alternative<StatEffectiveMultiplier>(modifier)) {
                    auto const& multiplier = std::get<StatEffectiveMultiplier>(modifier);
                    effectiveStats_[multiplier.statName].value *= multiplier.effectiveMultiplier;
                }
            }
        }
    }

    for (auto&& [name, resource] : resources_)
        refresh_resource_(resource);
}

std::optional<float> StatSet::resolve_resource_stat_(ResourceStat const& stat) const {
    if (std::holds_alternative<String>(stat))
        return stat_effective_value(std::get<String>(stat));
    if (std::holds_alternative<float>(stat))
        return std::get<float>(stat);
    return std::nullopt;
}

void StatSet::refresh_resource_(Resource& resource) const {
    auto newMax = resolve_resource_stat_(resource.max);
    if (newMax && *newMax < 0.0f)
        newMax = 0.0f;
    if (newMax != resource.maxValue) {
        if (newMax && *newMax > 0.0f && resource.maxValue && *resource.maxValue > 0.0f) {
            // Round ordinary ratios to float as before. Extreme ratios must not
            // overflow or lose their significant bits before multiplying the value.
            double ratio = static_cast<double>(*newMax) / *resource.maxValue;
            if (ratio >= std::numeric_limits<float>::min() &&
                ratio <= std::numeric_limits<float>::max() &&
                *newMax != std::numeric_limits<float>::max())
                resource.value *= static_cast<float>(ratio);
            else
                resource.value = static_cast<float>(resource.value * ratio);
        }
        resource.maxValue = newMax;
        if (newMax)
            resource.set_value(resource.value);
    }
    resource.regenRate = resolve_resource_stat_(resource.delta).value_or(0.0f);
}

float StatSet::Resource::set_value(float v) {
    if (maxValue)
        value = clamp(v, 0.0f, *maxValue);
    else
        value = std::max(v, 0.0f);
    return value;
}

std::expected<std::reference_wrapper<StatSet::Resource const>, StarException>
StatSet::get_resource_(String const& resourceName) const {
    if (auto r = resources_.find_ref(resourceName))
        return *r;
    return std::unexpected(
        StatusException::format("No such resource '{}' in StatSet", resourceName));
}

std::expected<std::reference_wrapper<StatSet::Resource>, StarException>
StatSet::get_resource_(String const& resourceName) {
    if (auto r = resources_.find_ref(resourceName))
        return *r;
    return std::unexpected(
        StatusException::format("No such resource '{}' in StatSet", resourceName));
}

std::expected<bool, StarException>
StatSet::consume_resource_value_(String const& resourceName, float amount, bool allowOverConsume) {
    if (amount < 0.0f)
        return std::unexpected(
            StatusException::format("StatSet, consumeResource called with negative amount '{}' {}",
                                    resourceName, amount));

    if (auto r = resources_.find_ref(resourceName)) {
        if (r->get().locked)
            return false;

        if (r->get().value >= amount) {
            r->get().set_value(r->get().value - amount);
            return true;
        } else if (r->get().value > 0.0f && allowOverConsume) {
            r->get().set_value(0.0f);
            return true;
        }
    }
    return false;
}

}  // namespace Star
