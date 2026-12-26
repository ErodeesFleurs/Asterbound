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
import star.performance;
import star.simulation_batches;
import star.simulation_graph;

import star.stat_set;

namespace Star {
namespace {

// Whole-map equality is the public no-op rule. Once a different map is
// installed even an otherwise equal entry can switch a multiplier from +0
// to -0, so the index must match the actual operands in the installed map.
bool same_modifier_input(StatModifier const& a, StatModifier const& b) {
    if (a.index() != b.index())
        return false;
    auto same = [&]<typename T>(float T::* field) {
        auto const& left = std::get<T>(a);
        auto const& right = std::get<T>(b);
        return std::bit_cast<std::uint32_t>(left.*field) ==
                   std::bit_cast<std::uint32_t>(right.*field) &&
               left.statName == right.statName;
    };
    if (std::holds_alternative<StatValueModifier>(a))
        return same(&StatValueModifier::value);
    if (std::holds_alternative<StatBaseMultiplier>(a))
        return same(&StatBaseMultiplier::baseMultiplier);
    if (std::holds_alternative<StatEffectiveMultiplier>(a))
        return same(&StatEffectiveMultiplier::effectiveMultiplier);
    return true;
}

}  // namespace

std::expected<void, StarException> StatSet::add_stat(String statName, float baseValue) {
    auto [entry, inserted] = baseStats_.try_emplace(std::move(statName), baseValue);
    if (!inserted)
        return std::unexpected(
            StatusException::format("Added duplicate stat named '{}' in StatSet", entry->first));
    if (modifiersByStat_.empty() && statDependencies_.empty())
        effectiveStats_.try_emplace(entry->first, baseValue);
    else
        recompute_(entry->first, baseValue);
    return {};
}

std::expected<void, StarException> StatSet::remove_stat(String const& statName) {
    if (!baseStats_.remove(statName))
        return std::unexpected(
            StatusException::format("No such base stat '{}' in StatSet", statName));
    recompute_(statName, std::nullopt);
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
            recompute_(statName, value);
        }
        return {};
    }
    return std::unexpected(StatusException::format("No such base stat '{}' in StatSet", statName));
}

std::expected<StatModifierGroupId, StarException>
StatSet::add_stat_modifier_group(List<StatModifier> modifiers, SimulationBatches const& batches) {
    bool empty = modifiers.empty();
    auto id = statModifierGroups_.emplace(std::move(modifiers));
    if (!id)
        return std::unexpected(std::move(id.error()));
    if (!empty) {
        auto changed = change_modifiers_(*id, {}, statModifierGroups_.find_ref(*id)->get(), batches);
        if (!changed) {
            statModifierGroups_.remove(*id);
            return std::unexpected(std::move(changed.error()));
        }
    }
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
    if (empty)
        return {};
    return change_modifiers_(groupId, {}, statModifierGroups_.find_ref(groupId)->get(), {});
}

bool StatSet::remove_stat_modifier_group(StatModifierGroupId groupId) {
    auto removed = statModifierGroups_.try_extract_value(groupId);
    if (!removed)
        return false;
    if (!removed->empty()) {
        ChangedStats changed;
        index_modifiers_(changed, groupId, *removed, false);
        recompute_changed_(changed);
    }
    return true;
}

void StatSet::clear_stat_modifiers() {
    if (statModifierGroups_.empty())
        return;
    for (auto const& [name, sequence] : modifiersByStat_)
        publish_stat_(name, baseStats_.maybe(name));
    modifiersByStat_.clear();
    statModifierGroups_.clear();
}

StatModifierGroupMap const& StatSet::all_stat_modifier_groups() const {
    return statModifierGroups_;
}

void StatSet::set_all_stat_modifier_groups(StatModifierGroupMap map) {
    if (statModifierGroups_ == map)
        return;

    // Merge the two ordered ID streams. A replacement can move a cap between
    // groups; publishing the intermediate removal would erase its balance.
    ChangedStats changed;
    auto old = statModifierGroups_.begin();
    auto next = map.begin();
    while (old != statModifierGroups_.end() || next != map.end()) {
        if (next == map.end() || (old != statModifierGroups_.end() && old->first < next->first)) {
            index_modifiers_(changed, old->first, old->second, false);
            ++old;
        } else if (old == statModifierGroups_.end() || next->first < old->first) {
            index_modifiers_(changed, next->first, next->second, true);
            ++next;
        } else {
            if (!std::ranges::equal(old->second, next->second, same_modifier_input)) {
                index_modifiers_(changed, old->first, old->second, false);
                index_modifiers_(changed, next->first, next->second, true);
            }
            ++old;
            ++next;
        }
    }
    recompute_changed_(changed);
    statModifierGroups_ = std::move(map);
}

StringList StatSet::effective_stat_names() const {
    return effectiveStats_.keys();
}

bool StatSet::is_effective_stat(String const& statName) const {
    return effectiveStats_.contains(statName);
}

float StatSet::stat_effective_value(String const& statName) const {
    return effectiveStats_.value(statName);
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
    auto const& definition = entry->second;
    bind_stat_({definition.row, StatDependency::Field::Maximum}, definition.max);
    bind_stat_({definition.row, StatDependency::Field::Rate}, definition.delta);
    return {};
}

std::expected<void, StarException> StatSet::remove_resource(String const& resourceName) {
    auto removed = resources_.try_extract_value(resourceName);
    if (!removed)
        return std::unexpected(
            StatusException::format("No such resource named '{}' in StatSet", resourceName));
    remap_resource_(*removed, std::nullopt);
    auto last = balances_.rows.size() - 1;
    if (removed->row != last) {
        balances_.rows[removed->row] = balances_.rows.back();
        balances_.wake(removed->row);
        for (auto& definition : resources_.value_view()) {
            if (definition.row == last) {
                remap_resource_(definition, removed->row);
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
    if (performance::ENABLED && performance::gMetricTotals)
        performance::gMetricTotals->status.rows += rows.size();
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
        if (!bits)
            continue;
        if (performance::ENABLED && performance::gMetricTotals)
            performance::gMetricTotals->status.awake += std::popcount(bits);

        // Batch independent native balances inside the owner's turn. Earlier
        // actors and the host's decision can still change any rate or bound.
        auto pending = bits;
        auto publish = [&](Resource& resource, int lane, float value) {
            auto before = std::bit_cast<std::uint32_t>(resource.value);
            resource.set_value(value);
            mirrorDirty |= before != std::bit_cast<std::uint32_t>(resource.value);
            // A small step can round away without reaching a bound.
            auto rate = resource.regenRate;
            if (forward && (rate == 0.f || (rate > 0.f && resource.maxValue == resource.value) ||
                            (rate < 0.f && resource.value == 0.f)))
                pending &= ~(std::uint64_t{1} << lane);
        };
        while (bits) {
            auto lane = std::countr_zero(bits);
            auto first = word * 64 + lane;
            if (((bits >> lane) & 15u) != 15u) {
                auto& row = rows[first];
                publish(row, lane, row.value + row.regenRate * dt);
                bits &= bits - 1;
                continue;
            }
            std::array<float, 4> next;
            for (int i = 0; i < 4; ++i) {
                auto const& row = rows[first + i];
                next[i] = row.value + row.regenRate * dt;
            }
            for (int i = 0; i < 4; ++i)
                publish(rows[first + i], lane + i, next[i]);
            bits &= ~(std::uint64_t{15} << lane);
            if (performance::ENABLED && performance::gMetricTotals)
                performance::gMetricTotals->status.batched += 4;
        }
        active[word] = pending;
    }
}

std::expected<void, StarException>
StatSet::change_modifiers_(StatModifierGroupId group, List<StatModifier> const& before,
                           List<StatModifier> const& after, SimulationBatches const& batches) {
    ChangedStats changed;
    index_modifiers_(changed, group, before, false);
    index_modifiers_(changed, group, after, true);
    // A long chain on one stat cannot be split without changing rounding.
    constexpr std::size_t MIN_ROWS = 16;
    if (!large_group(after.size()) || !batches.parallel(changed.size(), MIN_ROWS)) {
        recompute_changed_(changed);
        return {};
    }

    auto slots = SimulationBatches::partition_count(after.size(), MODIFIER_GRAIN);
    auto grain = std::max(MIN_ROWS, changed.size() / slots);
    auto folded = fold_changed_(changed, batches.shared_world(), grain);
    if (!folded) {
        // No values or resource bounds have been published. Undo only the
        // index splice, after all readers of its inline sequences have joined.
        changed.clear();
        index_modifiers_(changed, group, after, false);
        index_modifiers_(changed, group, before, true);
        for (auto name : changed) {
            auto sequence = modifiersByStat_.find(name.get());
            if (sequence->second.inputs.empty())
                modifiersByStat_.erase(sequence);
            else
                sequence->second.queued = false;
        }
    }
    return folded;
}

std::expected<void, StarException>
StatSet::fold_changed_(ChangedStats const& changed, SimulationBatches batches, std::size_t grain) {
    struct Input {
        std::span<ModifierInput const> operands;
        std::optional<float> base;
    };
    // No map operations, callbacks or erasures while borrowing the operand
    // runs. In particular, an inline run can move when a nearby stat retires.
    std::vector<Input> columns;
    columns.reserve(changed.size());
    for (auto name : changed) {
        auto& sequence = modifiersByStat_.find(name.get())->second;
        sequence.queued = false;
        columns.push_back({{sequence.inputs.data(), sequence.inputs.size()},
                           baseStats_.maybe(name.get())});
    }
    auto results = std::make_unique_for_overwrite<float[]>(changed.size());
    auto fold = [inputs = std::span<Input const>(columns),
                 values = std::span(results.get(), changed.size())](
                    std::size_t first, std::size_t end,
                    std::size_t) -> std::expected<void, StarException> {
        for (auto i = first; i < end; ++i)
            values[i] = fold_stat_(inputs[i].operands, inputs[i].base.value_or(0.f));
        return {};
    };

    enum class Job { Fold, Publish, Count };
    using R = TickResource;
    static constexpr SystemGraph<Job> PIPELINE{
        {Job::Fold, 0, RESOURCES<R::StatInputs>, RESOURCES<R::StatResults>, SystemThread::Worker},
        {Job::Publish, 0, RESOURCES<R::StatResults>, RESOURCES<R::Entities>}};
    return PIPELINE.run(batches, [&](Job job) -> std::expected<void, StarException> {
        if (job == Job::Fold)
            return batches.run(changed.size(), grain, fold);

        if (performance::ENABLED && performance::gMetricTotals)
            performance::gMetricTotals->combat.statRecomputes += changed.size();
        for (std::size_t i = 0; i < changed.size(); ++i) {
            auto const& name = changed[i].get();
            if (columns[i].operands.empty()) {
                modifiersByStat_.remove(name);
                publish_stat_(name, columns[i].base);
            } else {
                publish_stat_(name, results[i]);
            }
        }
        return {};
    });
}

void StatSet::index_modifiers_(ChangedStats& changed, StatModifierGroupId group,
                               List<StatModifier> const& modifiers, bool adding) {
    using Kind = ModifierInput::Kind;
    auto update = [&](String const& name, Kind kind, float amount) {
        auto& sequence = modifiersByStat_[name];
        // Borrow names from the two lists until publication, never from a
        // hash bucket that insertion or removal could relocate.
        if (!std::exchange(sequence.queued, true))
            changed.emplace_back(std::cref(name));
        auto& inputs = sequence.inputs;
        if (adding) {
            auto position = std::ranges::upper_bound(inputs, group, {}, &ModifierInput::group);
            inputs.insert(position, ModifierInput{group, kind, amount});
        } else {
            auto range = std::ranges::equal_range(inputs, group, {}, &ModifierInput::group);
            if (!range.empty())
                inputs.erase(range.begin(), range.end());
        }
    };
    for (auto const& modifier : modifiers) {
        if (std::holds_alternative<StatValueModifier>(modifier)) {
            auto const& addition = std::get<StatValueModifier>(modifier);
            update(addition.statName, Kind::Add, addition.value);
        } else if (std::holds_alternative<StatBaseMultiplier>(modifier)) {
            auto const& multiplier = std::get<StatBaseMultiplier>(modifier);
            update(multiplier.statName, Kind::Base, multiplier.baseMultiplier);
        } else if (std::holds_alternative<StatEffectiveMultiplier>(modifier)) {
            auto const& multiplier = std::get<StatEffectiveMultiplier>(modifier);
            update(multiplier.statName, Kind::Effective, multiplier.effectiveMultiplier);
        }
    }
}

void StatSet::recompute_changed_(ChangedStats const& changed) {
    for (auto name : changed)
        recompute_(name.get(), baseStats_.maybe(name.get()));
}

void StatSet::recompute_(String const& name, std::optional<float> base) {
    if (performance::ENABLED && performance::gMetricTotals)
        ++performance::gMetricTotals->combat.statRecomputes;
    auto sequence = modifiersByStat_.find(name);
    if (sequence == modifiersByStat_.end() || sequence->second.inputs.empty()) {
        if (sequence != modifiersByStat_.end())
            modifiersByStat_.erase(sequence);
        publish_stat_(name, base);
        return;
    }

    sequence->second.queued = false;
    auto const& inputs = sequence->second.inputs;
    publish_stat_(name, fold_stat_({inputs.data(), inputs.size()}, base.value_or(0.f)));
}

float StatSet::fold_stat_(std::span<ModifierInput const> inputs, float initial) {
    float value = initial;
    bool multiply = false;
    for (auto const& input : inputs) {
        if (input.kind == ModifierInput::Kind::Add)
            value += input.amount;
        else if (input.kind == ModifierInput::Kind::Base)
            value += (input.amount - 1.0f) * initial;
        else
            multiply = true;
    }
    if (multiply) {
        for (auto const& input : inputs) {
            if (input.kind == ModifierInput::Kind::Effective)
                value *= input.amount;
        }
    }
    return value;
}

void StatSet::publish_stat_(String const& name, std::optional<float> value) {
    // An absent stat still supplies zero to its dependents.
    float previous = value ? std::exchange(effectiveStats_[name], *value)
                           : effectiveStats_.try_extract_value(name).value_or(0.0f);
    float current = value.value_or(0.0f);
    if (std::bit_cast<std::uint32_t>(previous) == std::bit_cast<std::uint32_t>(current))
        return;
    if (auto dependencies = statDependencies_.find_ref(name)) {
        for (auto dependency : dependencies->get())
            refresh_dependency_(dependency, current);
    }
}

void StatSet::bind_stat_(StatDependency dependency, ResourceStat const& stat) {
    if (std::holds_alternative<String>(stat)) {
        auto const& name = std::get<String>(stat);
        statDependencies_[name].emplace_back(dependency);
        refresh_dependency_(dependency, stat_effective_value(name));
    } else if (std::holds_alternative<float>(stat)) {
        refresh_dependency_(dependency, std::get<float>(stat));
    }
}

void StatSet::remap_resource_(ResourceDefinition const& definition,
                              std::optional<std::size_t> newRow) {
    auto remap = [&](ResourceStat const& stat, StatDependency::Field field) {
        if (!std::holds_alternative<String>(stat))
            return;
        auto entry = statDependencies_.find(std::get<String>(stat));
        auto& links = entry->second;
        auto link = std::ranges::find(links, StatDependency{definition.row, field});
        if (newRow) {
            link->row = *newRow;
        } else {
            links.erase(link);
            if (links.empty())
                statDependencies_.erase(entry);
        }
    };
    remap(definition.max, StatDependency::Field::Maximum);
    remap(definition.delta, StatDependency::Field::Rate);
}

void StatSet::refresh_dependency_(StatDependency dependency, float value) {
    if (dependency.field == StatDependency::Field::Invulnerable) {
        invulnerable_ = value > 0.0f;
        return;
    }

    auto& resource = balances_.rows[dependency.row];
    if (dependency.field == StatDependency::Field::Rate) {
        if (value != resource.regenRate)
            balances_.wake(dependency.row);
        resource.regenRate = value;
        return;
    }
    float newMax = value < 0.0f ? 0.0f : value;
    if (newMax != resource.maxValue) {
        balances_.wake(dependency.row);
        balances_.mirrorDirty = true;
        if (newMax > 0.0f && resource.maxValue && *resource.maxValue > 0.0f) {
            // Round ordinary ratios to float as before. Extreme ratios must not
            // overflow or lose their significant bits before multiplying the value.
            double ratio = static_cast<double>(newMax) / *resource.maxValue;
            if (ratio >= std::numeric_limits<float>::min() &&
                ratio <= std::numeric_limits<float>::max() &&
                newMax != std::numeric_limits<float>::max())
                resource.value *= static_cast<float>(ratio);
            else
                resource.value = static_cast<float>(resource.value * ratio);
        }
        resource.maxValue = newMax;
        resource.set_value(resource.value);
    }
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
