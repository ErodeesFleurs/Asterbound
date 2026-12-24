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
    auto [entry, inserted] = resources_.try_emplace(std::move(resourceName), std::move(max),
                                                    std::move(delta), balances_.rows.size());
    if (!inserted)
        return std::unexpected(
            StatusException::format("Added duplicate resource named '{}' in StatSet",
                                    entry->first));
    if (balances_.rows.size() % 64 == 0)
        balances_.active.push_back(0);
    balances_.rows.emplace_back();
    refresh_resource_(entry->second);
    return {};
}

std::expected<void, StarException> StatSet::remove_resource(String const& resourceName) {
    auto removed = resources_.try_extract_value(resourceName);
    if (!removed)
        return std::unexpected(
            StatusException::format("No such resource named '{}' in StatSet", resourceName));
    auto last = balances_.rows.size() - 1;
    if (removed->row != last) {
        balances_.rows[removed->row] = balances_.rows.back();
        balances_.wake(removed->row);
        for (auto& definition : resources_.value_view()) {
            if (definition.row == last) {
                definition.row = removed->row;
                break;
            }
        }
    }
    balances_.rows.pop_back();
    if (last % 64 == 0)
        balances_.active.pop_back();
    else
        balances_.active.back() &= ~(std::uint64_t{1} << (last % 64));
    return {};
}

StringList StatSet::resource_names() const {
    return resources_.keys();
}

std::expected<StatSet::ResourceStat, StarException>
StatSet::resource_max(String const& resourceName) const {
    if (auto definition = resources_.find_ref(resourceName))
        return definition->get().max;
    return std::unexpected(
        StatusException::format("No such resource '{}' in StatSet", resourceName));
}

std::expected<StatSet::ResourceStat, StarException>
StatSet::resource_delta(String const& resourceName) const {
    if (auto definition = resources_.find_ref(resourceName))
        return definition->get().delta;
    return std::unexpected(
        StatusException::format("No such resource '{}' in StatSet", resourceName));
}

bool StatSet::is_resource(String const& resourceName) const {
    return resources_.contains(resourceName);
}

float StatSet::resource_value(String const& resourceName) const {
    if (auto definition = resources_.find_ref(resourceName))
        return balances_.rows[definition->get().row].value;
    return 0.0f;
}

std::expected<float, StarException> StatSet::set_resource_value(String const& resourceName,
                                                                float value) {
    auto resource = get_resource_(resourceName);
    if (!resource)
        return std::unexpected(std::move(resource.error()));
    return balances_.set(resource->get(), value);
}

std::expected<float, StarException> StatSet::modify_resource_value(String const& resourceName,
                                                                   float amount) {
    auto resource = get_resource_(resourceName);
    if (!resource)
        return std::unexpected(std::move(resource.error()));
    return balances_.set(resource->get(), resource->get().value + amount);
}

float StatSet::give_resource_value(String const& resourceName, float amount) {
    if (auto definition = resources_.find_ref(resourceName)) {
        auto& resource = balances_.rows[definition->get().row];
        float previousValue = resource.value;
        return balances_.set(resource, previousValue + amount) - previousValue;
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
    if (resource->get().locked != locked) {
        resource->get().locked = locked;
        balances_.mirrorDirty = true;
    }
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
    return balances_.set(resource->get(), percentage * *resource->get().maxValue);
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
    return balances_.set(resource->get(),
                         resource->get().value + percentage * *resource->get().maxValue);
}

void StatSet::advance_resources(float dt) {
    balances_.advance(dt);
}

float StatSet::ResourceBalances::set(Resource& resource, float value) {
    auto previous = std::bit_cast<std::uint32_t>(resource.value);
    resource.set_value(value);
    if (previous != std::bit_cast<std::uint32_t>(resource.value)) {
        wake(std::addressof(resource) - rows.data());
        mirrorDirty = true;
    }
    return resource.value;
}

void StatSet::ResourceBalances::advance(float dt) {
    if (dt == 0.0f)
        return;
    bool forward = dt > 0.0f && dt <= std::numeric_limits<float>::max();
    for (std::size_t word = 0; word < active.size(); ++word) {
        auto bits = active[word];
        // Reverse and non-finite steps must also evaluate sleeping rows.
        if (!forward) {
            auto count = std::min<std::size_t>(64, rows.size() - word * 64);
            bits = ~std::uint64_t{0} >> (64 - count);
        }
        auto pending = bits;
        while (bits) {
            auto lane = std::countr_zero(bits);
            bits &= bits - 1;
            auto& resource = rows[word * 64 + lane];
            float rate = resource.regenRate;
            auto before = std::bit_cast<std::uint32_t>(resource.value);
            resource.set_value(resource.value + rate * dt);
            mirrorDirty |= before != std::bit_cast<std::uint32_t>(resource.value);
            // A small step can round away without reaching a bound.
            if (forward && (rate == 0.f || (rate > 0.f && resource.maxValue == resource.value) ||
                            (rate < 0.f && resource.value == 0.f)))
                pending &= ~(std::uint64_t{1} << lane);
        }
        active[word] = pending;
    }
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

    for (auto const& definition : resources_.value_view())
        refresh_resource_(definition);
}

std::optional<float> StatSet::resolve_resource_stat_(ResourceStat const& stat) const {
    if (std::holds_alternative<String>(stat))
        return stat_effective_value(std::get<String>(stat));
    if (std::holds_alternative<float>(stat))
        return std::get<float>(stat);
    return std::nullopt;
}

void StatSet::refresh_resource_(ResourceDefinition const& definition) {
    auto& resource = balances_.rows[definition.row];
    auto newMax = resolve_resource_stat_(definition.max);
    if (newMax && *newMax < 0.0f)
        newMax = 0.0f;
    if (newMax != resource.maxValue) {
        balances_.wake(definition.row);
        balances_.mirrorDirty = true;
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
    float rate = resolve_resource_stat_(definition.delta).value_or(0.0f);
    if (rate != resource.regenRate)
        balances_.wake(definition.row);
    resource.regenRate = rate;
}

void StatSet::Resource::set_value(float v) {
    if (maxValue)
        value = clamp(v, 0.0f, *maxValue);
    else
        value = std::max(v, 0.0f);
}

std::expected<std::reference_wrapper<StatSet::Resource const>, StarException>
StatSet::get_resource_(String const& resourceName) const {
    if (auto definition = resources_.find_ref(resourceName))
        return std::ref(balances_.rows[definition->get().row]);
    return std::unexpected(
        StatusException::format("No such resource '{}' in StatSet", resourceName));
}

std::expected<std::reference_wrapper<StatSet::Resource>, StarException>
StatSet::get_resource_(String const& resourceName) {
    if (auto definition = resources_.find_ref(resourceName))
        return std::ref(balances_.rows[definition->get().row]);
    return std::unexpected(
        StatusException::format("No such resource '{}' in StatSet", resourceName));
}

std::expected<bool, StarException>
StatSet::consume_resource_value_(String const& resourceName, float amount, bool allowOverConsume) {
    if (amount < 0.0f)
        return std::unexpected(
            StatusException::format("StatSet, consumeResource called with negative amount '{}' {}",
                                    resourceName, amount));

    if (auto definition = resources_.find_ref(resourceName)) {
        auto& resource = balances_.rows[definition->get().row];
        if (resource.locked)
            return false;

        if (resource.value >= amount) {
            balances_.set(resource, resource.value - amount);
            return true;
        } else if (resource.value > 0.0f && allowOverConsume) {
            balances_.set(resource, 0.0f);
            return true;
        }
    }
    return false;
}

}  // namespace Star
