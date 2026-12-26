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
import star.simulation_batches;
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
read_stat_or_value(Json const& config, String const& statKey, String const& valueKey) {
    auto stat = config.opt<String>(statKey);
    if (!stat)
        return std::unexpected(std::move(stat.error()));
    if (*stat)
        return std::move(**stat);
    auto value = config.opt<float>(valueKey);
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
        for (auto const& [statName, statConfig] : (*stats)->get()) {
            auto baseValue = statConfig.get<float>("baseValue", 0.0f);
            if (!baseValue)
                return std::unexpected(std::move(baseValue.error()));
            auto added = collection->stats_.add_stat(statName, *baseValue);
            if (!added)
                return std::unexpected(std::move(added.error()));
        }
    }

    // Bind even when no base stat exists. Temporary Lua modifiers can create
    // and remove the effective stat repeatedly between two contact queries.
    collection->stats_.bind_stat_({std::dynamic_extent, StatSet::StatDependency::Field::Invulnerable},
                                  String("invulnerable"));

    auto resources = borrow_optional_object(config, "resources");
    if (!resources)
        return std::unexpected(std::move(resources.error()));
    using NamedBinding =
        std::pair<std::reference_wrapper<String const>, std::reference_wrapper<ResourceBinding>>;
    List<NamedBinding> orderedBindings;
    if (*resources) {
        auto const& entries = (*resources)->get();
        orderedBindings.reserve(entries.size());
        collection->stats_.balances_.rows.reserve(entries.size());
        collection->resourceBindings_.reserve(entries.size());
        for (auto const& [resourceName, resourceConfig] : entries) {
            auto maximum = read_stat_or_value(resourceConfig, "maxStat", "maxValue");
            if (!maximum)
                return std::unexpected(std::move(maximum.error()));
            auto delta = read_stat_or_value(resourceConfig, "deltaStat", "deltaValue");
            if (!delta)
                return std::unexpected(std::move(delta.error()));
            bool hasMaximum = !std::holds_alternative<std::monostate>(*maximum);
            auto added = collection->stats_.add_resource(resourceName, std::move(*maximum),
                                                         std::move(*delta));
            if (!added)
                return std::unexpected(std::move(added.error()));
            auto initial = read_resource_default_(resourceConfig, hasMaximum);
            if (!initial)
                return std::unexpected(std::move(initial.error()));
            auto applied = collection->apply_resource_default_(resourceName, *initial);
            if (!applied)
                return std::unexpected(std::move(applied.error()));
            auto row = collection->resourceBindings_.size();
            if (resourceName == "health")
                collection->actorRows_[std::to_underlying(ActorResource::Health)] = row;
            else if (resourceName == "energy")
                collection->actorRows_[std::to_underlying(ActorResource::Energy)] = row;
            else if (resourceName == "food")
                collection->actorRows_[std::to_underlying(ActorResource::Food)] = row;
            auto& binding = collection->resourceBindings_.emplace_back(*initial);
            orderedBindings.emplace_back(std::cref(resourceName), std::ref(binding));
        }
    }

    auto modifiersAdded = collection->add_net_element(collection->statModifiersNetState_);
    if (!modifiersAdded)
        return std::unexpected(std::move(modifiersAdded.error()));
    // The wire layout is modifier groups, then value and lock for each resource
    // in name order, independent of the configuration's iteration order.
    std::ranges::sort(orderedBindings, {},
                      [](NamedBinding const& entry) -> String const& { return entry.first.get(); });
    for (auto const& entry : orderedBindings) {
        auto& binding = entry.second.get();
        auto valueAdded = collection->add_net_element(binding.value);
        if (!valueAdded)
            return std::unexpected(std::move(valueAdded.error()));
        auto lockAdded = collection->add_net_element(binding.locked);
        if (!lockAdded)
            return std::unexpected(std::move(lockAdded.error()));
    }
    return collection;
}

std::expected<StatCollection::ResourceDefault, StarException>
StatCollection::read_resource_default_(Json const& config, bool hasMaximum) {
    auto initialValue = config.opt<float>("initialValue");
    if (!initialValue)
        return std::unexpected(std::move(initialValue.error()));
    if (*initialValue)
        return AbsoluteResourceValue{**initialValue};

    auto initialFraction = config.opt<float>("initialPercentage");
    if (!initialFraction)
        return std::unexpected(std::move(initialFraction.error()));
    if (*initialFraction)
        return ResourceMaximumFraction{**initialFraction};
    if (hasMaximum)
        return ResourceMaximumFraction{1.0f};
    return AbsoluteResourceValue{0.0f};
}

StringList StatCollection::stat_names() const {
    return stats_.effective_stat_names();
}

float StatCollection::stat(String const& statName) const {
    return stats_.stat_effective_value(statName);
}

bool StatCollection::stat_positive(String const& statName) const {
    return stat(statName) > 0.0f;
}

StringList StatCollection::resource_names() const {
    return stats_.resource_names();
}

bool StatCollection::is_resource(String const& resourceName) const {
    return stats_.is_resource(resourceName);
}

float StatCollection::actor_resource(ActorResource resource) const {
    auto row = actorRows_[std::to_underlying(resource)];
    return row == std::dynamic_extent ? 0.f : stats_.balances_.rows[row].value;
}

float StatCollection::resource(String const& resourceName) const {
    return stats_.resource_value(resourceName);
}

bool StatCollection::resource_positive(String const& resourceName) const {
    return resource(resourceName) > 0.0f;
}

std::expected<void, StarException> StatCollection::set_resource(String const& resourceName,
                                                                float value) {
    return stats_.set_resource_value(resourceName, value).transform([](float) {});
}

std::expected<void, StarException> StatCollection::modify_resource(String const& resourceName,
                                                                   float amount) {
    return stats_.modify_resource_value(resourceName, amount).transform([](float) {});
}

float StatCollection::give_resource(String const& resourceName, float amount) {
    return stats_.give_resource_value(resourceName, amount);
}

std::expected<bool, StarException> StatCollection::consume_resource(String const& resourceName,
                                                                    float amount) {
    return stats_.consume_resource_value(resourceName, amount);
}

std::expected<bool, StarException> StatCollection::over_consume_resource(String const& resourceName,
                                                                         float amount) {
    return stats_.over_consume_resource_value(resourceName, amount);
}

std::expected<bool, StarException>
StatCollection::resource_locked(String const& resourceName) const {
    return stats_.resource_locked(resourceName);
}

std::expected<void, StarException> StatCollection::set_resource_locked(String const& resourceName,
                                                                       bool locked) {
    return stats_.set_resource_locked(resourceName, locked);
}

std::expected<void, StarException> StatCollection::reset_resource(String const& resourceName) {
    if (auto definition = stats_.resources_.find_ref(resourceName))
        return reset_bound_resource_(resourceName, resourceBindings_[definition->get().row]);
    // Report the same missing-resource diagnostic as the other resource setters.
    return stats_.set_resource_locked(resourceName, false);
}

std::expected<void, StarException> StatCollection::reset_all_resources() {
    for (auto const& [resourceName, definition] : stats_.resources_) {
        auto reset = reset_bound_resource_(resourceName, resourceBindings_[definition.row]);
        if (!reset)
            return std::unexpected(std::move(reset.error()));
    }
    return {};
}

std::expected<void, StarException>
StatCollection::reset_bound_resource_(String const& resourceName, ResourceBinding const& binding) {
    auto unlocked = stats_.set_resource_locked(resourceName, false);
    if (!unlocked)
        return std::unexpected(std::move(unlocked.error()));
    return apply_resource_default_(resourceName, binding.initial);
}

std::expected<void, StarException>
StatCollection::apply_resource_default_(String const& resourceName,
                                        ResourceDefault const& initial) {
    if (std::holds_alternative<AbsoluteResourceValue>(initial))
        return set_resource(resourceName, std::get<AbsoluteResourceValue>(initial).value);
    return stats_
        .set_resource_percentage(resourceName, std::get<ResourceMaximumFraction>(initial).fraction)
        .transform([](float) {});
}

std::expected<std::optional<float>, StarException>
StatCollection::resource_max(String const& resourceName) const {
    return stats_.resource_max_value(resourceName);
}

std::expected<std::optional<float>, StarException>
StatCollection::resource_percentage(String const& resourceName) const {
    return stats_.resource_percentage(resourceName);
}

std::expected<float, StarException>
StatCollection::set_resource_percentage(String const& resourceName, float resourcePercentage) {
    return stats_.set_resource_percentage(resourceName, resourcePercentage);
}

std::expected<float, StarException>
StatCollection::modify_resource_percentage(String const& resourceName, float resourcePercentage) {
    return stats_.modify_resource_percentage(resourceName, resourcePercentage);
}

std::expected<StatModifierGroupId, StarException>
StatCollection::add_stat_modifier_group(List<StatModifier> modifiers,
                                        SimulationBatches const& batches) {
    auto added = stats_.add_stat_modifier_group(std::move(modifiers), batches);
    if (added)
        modifiers_changed_();
    return added;
}

void StatCollection::remove_stat_modifier_group(StatModifierGroupId modifierGroupId) {
    if (stats_.remove_stat_modifier_group(modifierGroupId))
        modifiers_changed_();
}

void StatCollection::clear_stat_modifiers() {
    if (!stats_.all_stat_modifier_groups().empty()) {
        stats_.clear_stat_modifiers();
        modifiers_changed_();
    }
}

void StatCollection::tick_master(float dt) {
    stats_.advance_resources(dt);
}

std::expected<void, StarException> StatCollection::net_elements_need_load(bool) {
    if (statModifiersNetState_.pull_updated()) {
        StatModifierGroupMap modifiers;
        for (auto const& [id, group] : statModifiersNetState_) {
            auto added = modifiers.try_emplace(id, group);
            if (!added)
                return std::unexpected(std::move(added.error()));
        }
        stats_.set_all_stat_modifier_groups(std::move(modifiers));
        ++modifierRevision_;
        statModifiersDirty_ = false;
    }
    // Applying modifiers can rescale resources. Restore the authoritative value
    // even when that field was unchanged in the delta.
    auto& balances = stats_.balances_;
    // Incoming mirrors can be interpolated or clamped before re-publication.
    balances.mirrorDirty = true;
    for (std::size_t i = 0; i < resourceBindings_.size(); ++i) {
        auto const& binding = resourceBindings_[i];
        auto& resource = balances.rows[i];
        balances.set(resource, binding.value.get());
        resource.locked = binding.locked.get();
    }
    return {};
}

std::expected<void, StarException> StatCollection::net_elements_need_store() {
    if (statModifiersDirty_) {
        statModifiersNetState_.set_contents(stats_.all_stat_modifier_groups());
        statModifiersDirty_ = false;
    }
    if (!std::exchange(stats_.balances_.mirrorDirty, false))
        return {};
    // Native rows and mirrors share configuration order; wire order is fixed
    // independently at registration. Each reader keeps its own delta cursor.
    for (std::size_t i = 0; i < resourceBindings_.size(); ++i) {
        auto const& resource = stats_.balances_.rows[i];
        auto& binding = resourceBindings_[i];
        binding.value.set(resource.value);
        binding.locked.set(resource.locked);
    }
    return {};
}

}  // namespace Star
