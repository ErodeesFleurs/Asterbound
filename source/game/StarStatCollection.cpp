import star.format;
import std;
import star.string;
import star.list;
import star.json;
import star.strong_typedef;
import star.data_stream;
import star.id_map;
import star.status_types;
import star.data_stream_extra;
import star.game_types;
import star.logging;

import star.stat_set;
import star.stat_collection;

namespace Star {
namespace {

std::expected<std::optional<std::reference_wrapper<JsonObject const>>, StarException>
borrow_optional_object(Json const& config, String const& key) {
    auto field = config.find(key);
    if (!field)
        return std::unexpected(std::move(field.error()));
    if (!*field || (*field)->get().is_null())
        return std::nullopt;
    auto object = (*field)->get().object_ref();
    if (!object)
        return std::unexpected(std::move(object.error()));
    return *object;
}

std::expected<StatSet::ResourceStat, StarException>
read_stat_or_value(Json const& config, String const& stat_key, String const& value_key) {
    auto stat = config.opt_string(stat_key);
    if (!stat)
        return std::unexpected(std::move(stat.error()));
    if (*stat)
        return std::move(**stat);
    auto value = config.opt_float(value_key);
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (*value)
        return **value;
    return std::monostate{};
}

}  // namespace

std::expected<std::shared_ptr<StatCollection>, StarException>
StatCollection::create(Json const& config) {
    auto collection = std::make_shared<StatCollection>(ConstructionKey{});
    auto stats = borrow_optional_object(config, "stats");
    if (!stats)
        return std::unexpected(std::move(stats.error()));
    if (*stats) {
        for (auto const& [stat_name, stat_config] : (*stats)->get()) {
            auto base_value = stat_config.get_float("baseValue", 0.0f);
            if (!base_value)
                return std::unexpected(std::move(base_value.error()));
            auto added = collection->m_stats.add_stat(stat_name, *base_value);
            if (!added)
                return std::unexpected(std::move(added.error()));
        }
    }

    auto resources = borrow_optional_object(config, "resources");
    if (!resources)
        return std::unexpected(std::move(resources.error()));
    using ResourceBindingRef = std::reference_wrapper<ResourceBindings::value_type>;
    List<ResourceBindingRef> ordered_bindings;
    if (*resources) {
        auto const& entries = (*resources)->get();
        ordered_bindings.reserve(entries.size());
        collection->m_resource_bindings.reserve(entries.size());
        for (auto const& [resource_name, resource_config] : entries) {
            auto maximum = read_stat_or_value(resource_config, "maxStat", "maxValue");
            if (!maximum)
                return std::unexpected(std::move(maximum.error()));
            auto delta = read_stat_or_value(resource_config, "deltaStat", "deltaValue");
            if (!delta)
                return std::unexpected(std::move(delta.error()));
            bool has_maximum = !std::holds_alternative<std::monostate>(*maximum);
            auto added = collection->m_stats.add_resource(resource_name, std::move(*maximum),
                                                          std::move(*delta));
            if (!added)
                return std::unexpected(std::move(added.error()));
            auto initial = read_resource_default(resource_config, has_maximum);
            if (!initial)
                return std::unexpected(std::move(initial.error()));
            auto applied = collection->apply_resource_default(resource_name, *initial);
            if (!applied)
                return std::unexpected(std::move(applied.error()));
            auto binding =
                collection->m_resource_bindings.try_emplace(resource_name, *initial).first;
            ordered_bindings.emplace_back(*binding);
        }
    }

    auto modifiers_added = collection->add_net_element(collection->m_stat_modifiers_net_state);
    if (!modifiers_added)
        return std::unexpected(std::move(modifiers_added.error()));
    // The wire layout is modifier groups, then value and lock for each resource
    // in name order, independent of the configuration's iteration order.
    std::ranges::sort(ordered_bindings, {},
                      [](ResourceBindingRef entry) -> String const& { return entry.get().first; });
    for (auto entry : ordered_bindings) {
        auto& binding = entry.get().second;
        auto value_added = collection->add_net_element(binding.value);
        if (!value_added)
            return std::unexpected(std::move(value_added.error()));
        auto lock_added = collection->add_net_element(binding.locked);
        if (!lock_added)
            return std::unexpected(std::move(lock_added.error()));
    }
    return collection;
}

std::expected<StatCollection::ResourceDefault, StarException>
StatCollection::read_resource_default(Json const& config, bool has_maximum) {
    auto initial_value = config.opt_float("initialValue");
    if (!initial_value)
        return std::unexpected(std::move(initial_value.error()));
    if (*initial_value)
        return AbsoluteResourceValue{**initial_value};

    auto initial_fraction = config.opt_float("initialPercentage");
    if (!initial_fraction)
        return std::unexpected(std::move(initial_fraction.error()));
    if (*initial_fraction)
        return ResourceMaximumFraction{**initial_fraction};
    if (has_maximum)
        return ResourceMaximumFraction{1.0f};
    return AbsoluteResourceValue{0.0f};
}

StringList StatCollection::stat_names() const {
    return m_stats.effective_stat_names();
}

float StatCollection::stat(String const& stat_name) const {
    return m_stats.stat_effective_value(stat_name);
}

bool StatCollection::stat_positive(String const& stat_name) const {
    return stat(stat_name) > 0.0f;
}

StringList StatCollection::resource_names() const {
    return m_stats.resource_names();
}

bool StatCollection::is_resource(String const& resource_name) const {
    return m_stats.is_resource(resource_name);
}

float StatCollection::resource(String const& resource_name) const {
    return m_stats.resource_value(resource_name);
}

bool StatCollection::resource_positive(String const& resource_name) const {
    return resource(resource_name) > 0.0f;
}

std::expected<void, StarException> StatCollection::set_resource(String const& resource_name,
                                                                float value) {
    return m_stats.set_resource_value(resource_name, value).transform([](float) {});
}

std::expected<void, StarException> StatCollection::modify_resource(String const& resource_name,
                                                                   float amount) {
    return m_stats.modify_resource_value(resource_name, amount).transform([](float) {});
}

float StatCollection::give_resource(String const& resource_name, float amount) {
    return m_stats.give_resource_value(resource_name, amount);
}

std::expected<bool, StarException> StatCollection::consume_resource(String const& resource_name,
                                                                    float amount) {
    return m_stats.consume_resource_value(resource_name, amount);
}

std::expected<bool, StarException>
StatCollection::over_consume_resource(String const& resource_name, float amount) {
    return m_stats.over_consume_resource_value(resource_name, amount);
}

std::expected<bool, StarException>
StatCollection::resource_locked(String const& resource_name) const {
    return m_stats.resource_locked(resource_name);
}

std::expected<void, StarException> StatCollection::set_resource_locked(String const& resource_name,
                                                                       bool locked) {
    return m_stats.set_resource_locked(resource_name, locked);
}

std::expected<void, StarException> StatCollection::reset_resource(String const& resource_name) {
    if (auto binding = m_resource_bindings.find_ref(resource_name))
        return reset_bound_resource(resource_name, binding->get());
    // Report the same missing-resource diagnostic as the other resource setters.
    return m_stats.set_resource_locked(resource_name, false);
}

std::expected<void, StarException> StatCollection::reset_all_resources() {
    for (auto const& [resource_name, binding] : m_resource_bindings) {
        auto reset = reset_bound_resource(resource_name, binding);
        if (!reset)
            return std::unexpected(std::move(reset.error()));
    }
    return {};
}

std::expected<void, StarException>
StatCollection::reset_bound_resource(String const& resource_name, ResourceBinding const& binding) {
    auto unlocked = m_stats.set_resource_locked(resource_name, false);
    if (!unlocked)
        return std::unexpected(std::move(unlocked.error()));
    return apply_resource_default(resource_name, binding.initial);
}

std::expected<void, StarException>
StatCollection::apply_resource_default(String const& resource_name,
                                       ResourceDefault const& initial) {
    if (std::holds_alternative<AbsoluteResourceValue>(initial))
        return set_resource(resource_name, std::get<AbsoluteResourceValue>(initial).value);
    return m_stats
        .set_resource_percentage(resource_name, std::get<ResourceMaximumFraction>(initial).fraction)
        .transform([](float) {});
}

std::expected<std::optional<float>, StarException>
StatCollection::resource_max(String const& resource_name) const {
    return m_stats.resource_max_value(resource_name);
}

std::expected<std::optional<float>, StarException>
StatCollection::resource_percentage(String const& resource_name) const {
    return m_stats.resource_percentage(resource_name);
}

std::expected<float, StarException>
StatCollection::set_resource_percentage(String const& resource_name, float resource_percentage) {
    return m_stats.set_resource_percentage(resource_name, resource_percentage);
}

std::expected<float, StarException>
StatCollection::modify_resource_percentage(String const& resource_name, float resource_percentage) {
    return m_stats.modify_resource_percentage(resource_name, resource_percentage);
}

std::expected<StatModifierGroupId, StarException>
StatCollection::add_stat_modifier_group(List<StatModifier> modifiers) {
    auto added = m_stats.add_stat_modifier_group(std::move(modifiers));
    if (added)
        m_stat_modifiers_dirty = true;
    return added;
}

void StatCollection::remove_stat_modifier_group(StatModifierGroupId modifier_group_id) {
    if (m_stats.remove_stat_modifier_group(modifier_group_id))
        m_stat_modifiers_dirty = true;
}

void StatCollection::clear_stat_modifiers() {
    if (!m_stats.all_stat_modifier_groups().empty()) {
        m_stats.clear_stat_modifiers();
        m_stat_modifiers_dirty = true;
    }
}

void StatCollection::tick_master(float dt) {
    m_stats.advance_resources(dt);
}

std::expected<void, StarException> StatCollection::net_elements_need_load(bool) {
    if (m_stat_modifiers_net_state.pull_updated()) {
        StatModifierGroupMap modifiers;
        for (auto const& [id, group] : m_stat_modifiers_net_state) {
            auto added = modifiers.try_emplace(id, group);
            if (!added)
                return std::unexpected(std::move(added.error()));
        }
        m_stats.set_all_stat_modifier_groups(std::move(modifiers));
        m_stat_modifiers_dirty = false;
    }
    // Applying modifiers can rescale resources. Restore the authoritative value
    // even when that field was unchanged in the delta.
    for (auto const& [resource_name, binding] : m_resource_bindings) {
        auto value_set = m_stats.set_resource_value(resource_name, binding.value.get());
        if (!value_set)
            return std::unexpected(std::move(value_set.error()));
        auto lock_set = m_stats.set_resource_locked(resource_name, binding.locked.get());
        if (!lock_set)
            return std::unexpected(std::move(lock_set.error()));
    }
    return {};
}

std::expected<void, StarException> StatCollection::net_elements_need_store() {
    if (m_stat_modifiers_dirty) {
        m_stat_modifiers_net_state.set_contents(m_stats.all_stat_modifier_groups());
        m_stat_modifiers_dirty = false;
    }
    m_stats.for_each_resource([&](String const& resource_name, float value, bool locked) {
        // Construction adds one binding for every resource; neither set changes afterwards.
        auto& binding = m_resource_bindings.find(resource_name)->second;
        binding.value.set(value);
        binding.locked.set(locked);
    });
    return {};
}

}  // namespace Star
