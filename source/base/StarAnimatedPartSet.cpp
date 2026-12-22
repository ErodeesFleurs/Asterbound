import std;
import star.string;
import star.format;
import star.json;
import star.json_extra;
import star.ordered_map;
import star.matrix3;
import star.vector;
import star.animated_part_set;
import star.animation_timing;
import star.math_common;
import star.interpolation;

namespace Star {

AnimatedPartSet::SampleIdentity::SampleIdentity() {
    static std::atomic<std::uint64_t> nextId{1};
    value = nextId.fetch_add(1, std::memory_order_relaxed);
}

AnimatedPartSet::AnimatedPartSet() = default;

AnimatedPartSet& AnimatedPartSet::operator=(AnimatedPartSet const& other) {
    if (this != &other) {
        sampleIdentity_.value = SampleIdentity{}.value;
        mutablePartsExposed_ = mutablePartsExposed_ || other.mutablePartsExposed_;
        stateTypes_ = other.stateTypes_;
        parts_ = other.parts_;
        animatorVersion_ = other.animatorVersion_;
        sampleConfiguration_ = other.sampleConfiguration_;
    }
    return *this;
}

AnimatedPartSet& AnimatedPartSet::operator=(AnimatedPartSet&& other) {
    if (this != &other) {
        sampleIdentity_.value = SampleIdentity{}.value;
        mutablePartsExposed_ = mutablePartsExposed_ || other.mutablePartsExposed_;
        stateTypes_ = std::move(other.stateTypes_);
        parts_ = std::move(other.parts_);
        animatorVersion_ = other.animatorVersion_;
        sampleConfiguration_ = std::move(other.sampleConfiguration_);
    }
    return *this;
}

std::expected<AnimatedPartSet, StarException>
AnimatedPartSet::create(Json config, std::uint8_t animatorVersion) {
    AnimatedPartSet result;
    result.animatorVersion_ = animatorVersion;
    auto stateTypes = config.get("stateTypes", JsonObject());
    if (!stateTypes)
        return std::unexpected(std::move(stateTypes.error()));
    auto stateTypeEntries = stateTypes->iterate_object();
    if (!stateTypeEntries)
        return std::unexpected(std::move(stateTypeEntries.error()));
    for (auto const& [stateTypeName, stateTypeConfig] : *stateTypeEntries) {
        if (animatorVersion > 0 && !stateTypeConfig.is_type(Json::Type::Object))
            continue;
        StateType newStateType;
        auto priority = stateTypeConfig.get_float("priority", 0.0f);
        if (!priority)
            return std::unexpected(std::move(priority.error()));
        newStateType.priority = *priority;
        auto enabled = stateTypeConfig.get_bool("enabled", true);
        if (!enabled)
            return std::unexpected(std::move(enabled.error()));
        newStateType.enabled = *enabled;
        auto defaultState = stateTypeConfig.get_string("default", "");
        if (!defaultState)
            return std::unexpected(std::move(defaultState.error()));
        newStateType.defaultState = std::move(*defaultState);
        auto properties = stateTypeConfig.get_object("properties", {});
        if (!properties)
            return std::unexpected(std::move(properties.error()));
        newStateType.stateTypeProperties = std::move(*properties);
        auto states = stateTypeConfig.get("states", JsonObject());
        if (!states)
            return std::unexpected(std::move(states.error()));
        auto stateEntries = states->iterate_object();
        if (!stateEntries)
            return std::unexpected(std::move(stateEntries.error()));
        for (auto const& [stateName, stateConfig] : *stateEntries) {
            if (animatorVersion > 0 && !stateConfig.is_type(Json::Type::Object))
                continue;
            auto newState = std::make_shared<State>();
            auto frames = stateConfig.get_int("frames", 1);
            if (!frames)
                return std::unexpected(std::move(frames.error()));
            if (*frames < 1 || *frames > std::numeric_limits<int>::max())
                return std::unexpected(AnimatedPartSetException(
                    Star::format("Animation frame count out of range for state '{}/{}'",
                                 stateTypeName, stateName)));
            newState->frames = *frames;
            auto cycle = stateConfig.get_double("cycle", 1.0);
            if (!cycle)
                return std::unexpected(std::move(cycle.error()));
            auto checkedCycle = checked_animation_cycle(*cycle);
            if (!checkedCycle)
                return std::unexpected(AnimatedPartSetException(
                    Star::format("Animation cycle must be finite and representable "
                                 "for state '{}/{}'",
                                 stateTypeName, stateName)));
            newState->cycle = *checkedCycle;
            auto modeName = stateConfig.get_string("mode", "end");
            if (!modeName)
                return std::unexpected(std::move(modeName.error()));
            auto mode = string_to_animation_mode_(*modeName);
            if (!mode)
                return std::unexpected(std::move(mode.error()));
            newState->animationMode = *mode;
            auto transition = stateConfig.get_string("transition", "");
            if (!transition)
                return std::unexpected(std::move(transition.error()));
            newState->transitionState = std::move(*transition);
            auto stateProperties = stateConfig.get_object("properties", {});
            if (!stateProperties)
                return std::unexpected(std::move(stateProperties.error()));
            newState->stateProperties = std::move(*stateProperties);
            auto frameProperties = stateConfig.get_object("frameProperties", {});
            if (!frameProperties)
                return std::unexpected(std::move(frameProperties.error()));
            newState->stateFrameProperties = std::move(*frameProperties);
            newStateType.states[stateName] = std::move(newState);
        }
        newStateType.states.sort_by_key();
        newStateType.activeState.stateTypeName = stateTypeName;
        newStateType.activeState.reverse = false;
        newStateType.activeStateDirty = true;
        if (newStateType.defaultState.empty() && !newStateType.states.empty())
            newStateType.defaultState = newStateType.states.begin()->first;
        result.stateTypes_[stateTypeName] = std::move(newStateType);
    }
    result.stateTypes_.sort(
        [](auto const& a, auto const& b) { return b.second.priority < a.second.priority; });
    auto parts = config.get("parts", JsonObject());
    if (!parts)
        return std::unexpected(std::move(parts.error()));
    auto partEntries = parts->iterate_object();
    if (!partEntries)
        return std::unexpected(std::move(partEntries.error()));
    for (auto const& [partName, partConfig] : *partEntries) {
        if (animatorVersion > 0 && !partConfig.is_type(Json::Type::Object))
            continue;
        Part newPart;
        auto properties = partConfig.get_object("properties", {});
        if (!properties)
            return std::unexpected(std::move(properties.error()));
        newPart.partProperties = std::move(*properties);
        auto partStates = partConfig.get("partStates", JsonObject());
        if (!partStates)
            return std::unexpected(std::move(partStates.error()));
        auto partStateTypes = partStates->iterate_object();
        if (!partStateTypes)
            return std::unexpected(std::move(partStateTypes.error()));
        for (auto const& [stateTypeName, stateTypeConfig] : *partStateTypes) {
            auto states = stateTypeConfig.iterate_object();
            if (!states)
                return std::unexpected(std::move(states.error()));
            for (auto const& [stateName, initialStateConfig] : *states) {
                auto stateConfig = initialStateConfig;
                if (animatorVersion > 0 && stateConfig.is_type(Json::Type::String)) {
                    auto name = stateConfig.to_string();
                    if (!name)
                        return std::unexpected(std::move(name.error()));
                    auto target = stateTypeConfig.get(*name);
                    if (!target)
                        return std::unexpected(std::move(target.error()));
                    stateConfig = std::move(*target);
                }
                if (animatorVersion > 0 && !stateConfig.is_type(Json::Type::Object))
                    continue;
                auto properties = stateConfig.get_object("properties", {});
                if (!properties)
                    return std::unexpected(std::move(properties.error()));
                auto frames = stateConfig.get_object("frameProperties", {});
                if (!frames)
                    return std::unexpected(std::move(frames.error()));
                newPart.partStates[stateTypeName][stateName] =
                    PartState{.partStateProperties = std::move(*properties),
                              .partStateFrameProperties = std::move(*frames)};
            }
        }
        newPart.activePart.partName = partName;
        result.parts_[partName] = std::move(newPart);
    }
    std::size_t stateIndex = 0;
    for (auto& [name, type] : result.stateTypes_) {
        type.presentationIndex = stateIndex++;
        auto state = type.states.get(type.defaultState);
        if (!state)
            return std::unexpected(std::move(state.error()));
        type.activeState.stateName = type.defaultState;
        type.activeStateReference = state->get();
    }
    std::size_t partIndex = 0;
    for (auto&& entry : result.parts_)
        entry.second.presentationIndex = partIndex++;
    auto source = config.object_ptr();
    if (!source)
        return std::unexpected(std::move(source.error()));
    result.sampleConfiguration_ = std::move(*source);
    return result;
}

StringList AnimatedPartSet::state_types() const {
    return stateTypes_.keys();
}

std::expected<void, StarException> AnimatedPartSet::set_state_type_enabled(String const& name,
                                                                           bool enabled) {
    auto stateType = stateTypes_.get(name);
    if (!stateType)
        return std::unexpected(std::move(stateType.error()));
    if (stateType->get().enabled != enabled) {
        stateType->get().enabled = enabled;
        invalidate_logical_parts_();
    }
    return {};
}

std::expected<void, StarException>
AnimatedPartSet::set_enabled_state_types(StringList const& names) {
    for (auto const& name : names) {
        auto found = stateTypes_.get(name);
        if (!found)
            return std::unexpected(std::move(found.error()));
    }
    for (auto& pair : stateTypes_)
        pair.second.enabled = false;
    for (auto const& name : names) {
        auto stateType = stateTypes_.get(name);
        if (!stateType)
            return std::unexpected(std::move(stateType.error()));
        stateType->get().enabled = true;
    }
    invalidate_logical_parts_();
    return {};
}

std::expected<bool, StarException> AnimatedPartSet::state_type_enabled(String const& name) const {
    auto stateType = stateTypes_.get(name);
    if (!stateType)
        return std::unexpected(std::move(stateType.error()));
    return stateType->get().enabled;
}

std::expected<StringList, StarException> AnimatedPartSet::states(String const& name) const {
    auto stateType = stateTypes_.get(name);
    if (!stateType)
        return std::unexpected(std::move(stateType.error()));
    return stateType->get().states.keys();
}

StringList AnimatedPartSet::part_names() const {
    return parts_.keys();
}

bool AnimatedPartSet::sample_prepared_(Sample const& sample) const {
    return sample.ownerId == sampleIdentity_.value && sample.states.size() == stateTypes_.size() &&
           sample.parts.size() == parts_.size();
}

void AnimatedPartSet::invalidate_logical_parts_() {
    for (auto&& [name, part] : parts_)
        part.activePartDirty = true;
}

void AnimatedPartSet::invalidate_sample_parts_(Sample& sample) {
    if (++sample.partGeneration == 0) {
        for (auto& part : sample.parts)
            part.generation = 0;
        ++sample.partGeneration;
    }
}

void AnimatedPartSet::prepare_sample(Sample& sample, float interpolation) const {
    sample.interpolation = std::clamp(interpolation, 0.f, 1.f);
    sample.states.resize(stateTypes_.size());
    bool sameConfiguration = !sample.logicalReset && sample.configuration == sampleConfiguration_ &&
                             sample.animatorVersion == animatorVersion_;
    bool samePartLayout = !mutablePartsExposed_ && sameConfiguration &&
                          sample.ownerId == sampleIdentity_.value &&
                          sample.parts.size() == parts_.size();
    sample.parts.resize(parts_.size());
    invalidate_sample_parts_(sample);
    sample.ownerId = sampleIdentity_.value;
    sample.logicalReset = false;
    sample.configuration = sampleConfiguration_;
    sample.animatorVersion = animatorVersion_;
    for (auto& cache : sample.states) {
        cache.dirty = true;
        cache.initialized = false;
        cache.overrideState.reset();
        if (!sameConfiguration)
            cache.propertyState.reset();
    }
    // Immutable parts keep their assigned presentation indices for this owner.
    if (samePartLayout)
        return;
    std::size_t index = 0;
    for (auto const& entry : parts_) {
        if (mutablePartsExposed_)
            entry.second.presentationIndex = index++;
        auto& cache = sample.parts[entry.second.presentationIndex];
        if (!sameConfiguration || mutablePartsExposed_ || cache.part.partName != entry.first) {
            cache.propertiesValid = false;
            cache.part.partName = entry.first;
        }
    }
}

std::expected<bool, StarException>
AnimatedPartSet::set_presentation_state(String const& type, String const& name, bool alwaysStart,
                                        bool reverse, Sample& sample) const {
    if (!sample_prepared_(sample))
        return std::unexpected(AnimatedPartSetException("Unprepared animation sample"));
    auto entry = stateTypes_.get(type);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    auto& stateType = entry->get();
    if (!sample.logicalReset) {
        auto fresh = freshen_active_state_(stateType, std::ref(sample));
        if (!fresh)
            return std::unexpected(std::move(fresh.error()));
    }
    auto& active = sample.states[stateType.presentationIndex].state;
    if (active.stateName == name && active.reverse == reverse && !alwaysStart)
        return false;
    auto state = stateType.states.get(name);
    if (!state)
        return std::unexpected(std::move(state.error()));
    active.stateName = name;
    active.timer = 0;
    active.reverse = reverse;
    sample.states[stateType.presentationIndex].overrideState = state->get();
    sample.states[stateType.presentationIndex].dirty = true;
    invalidate_sample_parts_(sample);
    return true;
}

std::expected<bool, StarException> AnimatedPartSet::set_active_state(String const& stateTypeName,
                                                                     String const& stateName,
                                                                     bool alwaysStart,
                                                                     bool reverse) {
    auto found = stateTypes_.get(stateTypeName);
    if (!found)
        return std::unexpected(std::move(found.error()));
    auto& stateType = found->get();
    if (stateType.activeState.stateName != stateName || alwaysStart ||
        stateType.activeState.reverse != reverse) {
        auto state = stateType.states.get(stateName);
        if (!state)
            return std::unexpected(std::move(state.error()));
        stateType.activeState.stateName = stateName;
        stateType.activeState.timer = 0.0f;
        stateType.previousTimer = stateType.timerAdvance = 0;
        stateType.activeState.frameProgress = 0.0f;
        stateType.activeState.reverse = reverse;
        stateType.activeStateReference = state->get();
        stateType.activeStateDirty = true;
        invalidate_logical_parts_();
        return true;
    }
    return false;
}

std::expected<void, StarException> AnimatedPartSet::restart_state(String const& name) {
    auto stateType = stateTypes_.get(name);
    if (!stateType)
        return std::unexpected(std::move(stateType.error()));
    stateType->get().activeState.timer = 0.0f;
    stateType->get().previousTimer = stateType->get().timerAdvance = 0;
    stateType->get().activeStateDirty = true;
    invalidate_logical_parts_();
    return {};
}

std::expected<std::reference_wrapper<AnimatedPartSet::ActiveStateInformation const>, StarException>
AnimatedPartSet::active_state(String const& name) const {
    auto entry = stateTypes_.get(name);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    return resolve_state_(entry->get(), std::nullopt);
}

std::expected<std::reference_wrapper<AnimatedPartSet::ActiveStateInformation const>, StarException>
AnimatedPartSet::active_state(String const& name, Sample& sample) const {
    if (!sample_prepared_(sample))
        return std::unexpected(AnimatedPartSetException("Unprepared animation sample"));
    auto entry = stateTypes_.get(name);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    return resolve_state_(entry->get(), std::ref(sample));
}

std::expected<std::reference_wrapper<AnimatedPartSet::ActivePartInformation const>, StarException>
AnimatedPartSet::active_part(String const& name) const {
    auto entry = parts_.get(name);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    return resolve_part_(entry->get(), std::nullopt);
}

std::expected<std::reference_wrapper<AnimatedPartSet::ActivePartInformation const>, StarException>
AnimatedPartSet::active_part(String const& name, Sample& sample) const {
    if (!sample_prepared_(sample))
        return std::unexpected(AnimatedPartSetException("Unprepared animation sample"));
    auto entry = parts_.get(name);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    return resolve_part_(entry->get(), std::ref(sample));
}

std::expected<std::reference_wrapper<AnimatedPartSet::ActivePartInformation const>, StarException>
AnimatedPartSet::active_part(Part const& part) const {
    return resolve_part_(part, std::nullopt);
}

std::expected<std::reference_wrapper<AnimatedPartSet::ActivePartInformation const>, StarException>
AnimatedPartSet::active_part(Part const& part, Sample& sample) const {
    if (!sample_prepared_(sample))
        return std::unexpected(AnimatedPartSetException("Unprepared animation sample"));
    return resolve_part_(part, std::ref(sample));
}

std::expected<std::reference_wrapper<AnimatedPartSet::ActiveStateInformation const>, StarException>
AnimatedPartSet::resolve_state_(StateType const& entry,
                                std::optional<std::reference_wrapper<Sample>> sample) const {
    if (sample && entry.presentationIndex >= sample->get().states.size())
        return std::unexpected(AnimatedPartSetException("Invalid animation state index"));
    auto fresh = freshen_active_state_(entry, sample);
    if (!fresh)
        return std::unexpected(std::move(fresh.error()));
    return std::cref(sample ? sample->get().states[entry.presentationIndex].state
                            : entry.activeState);
}

std::expected<std::reference_wrapper<AnimatedPartSet::ActivePartInformation const>, StarException>
AnimatedPartSet::resolve_part_(Part const& entry,
                               std::optional<std::reference_wrapper<Sample>> sample) const {
    if (sample && entry.presentationIndex >= sample->get().parts.size())
        return std::unexpected(AnimatedPartSetException("Invalid animation part index"));
    auto fresh = freshen_active_part_(entry, sample);
    if (!fresh)
        return std::unexpected(std::move(fresh.error()));
    return std::cref(sample ? sample->get().parts[entry.presentationIndex].part : entry.activePart);
}

std::expected<std::reference_wrapper<AnimatedPartSet::State const>, StarException>
AnimatedPartSet::get_state(String const& type, String const& name) const {
    auto stateType = stateTypes_.get(type);
    if (!stateType)
        return std::unexpected(std::move(stateType.error()));
    auto state = stateType->get().states.get(name);
    if (!state)
        return std::unexpected(std::move(state.error()));
    return std::cref(*state->get());
}

StringMap<AnimatedPartSet::Part> const& AnimatedPartSet::const_parts() const {
    return parts_;
}

StringMap<AnimatedPartSet::Part>& AnimatedPartSet::parts() {
    // The caller may retain this reference and edit it without another parts()
    // call. Never reuse composed part properties across prepares after exposure.
    mutablePartsExposed_ = true;
    return parts_;
}

std::expected<std::size_t, StarException>
AnimatedPartSet::active_state_index(String const& name) const {
    auto stateType = stateTypes_.get(name);
    if (!stateType)
        return std::unexpected(std::move(stateType.error()));
    auto index = stateType->get().states.index_of(stateType->get().activeState.stateName);
    if (!index)
        return std::unexpected(AnimatedPartSetException("Active animation state is missing"));
    return *index;
}

std::expected<bool, StarException> AnimatedPartSet::active_state_reverse(String const& name) const {
    auto stateType = stateTypes_.get(name);
    if (!stateType)
        return std::unexpected(std::move(stateType.error()));
    return stateType->get().activeState.reverse;
}

std::expected<bool, StarException> AnimatedPartSet::set_active_state_index(String const& name,
                                                                           std::size_t index,
                                                                           bool alwaysStart,
                                                                           bool reverse) {
    auto stateType = stateTypes_.get(name);
    if (!stateType)
        return std::unexpected(std::move(stateType.error()));
    auto stateName = stateType->get().states.key_at(index);
    if (!stateName)
        return std::unexpected(std::move(stateName.error()));
    return set_active_state(name, stateName->get(), alwaysStart, reverse);
}

std::expected<void, StarException> AnimatedPartSet::update(float dt) {
    // Only transitions can fail. Check them before touching timers or logical caches.
    for (auto const& [name, type] : stateTypes_) {
        auto const& state = *type.activeStateReference;
        if (state.animationMode == Transition && type.activeState.timer + dt > state.cycle) {
            auto next = type.states.get(state.transitionState);
            if (!next)
                return std::unexpected(std::move(next.error()));
        }
    }

    for (auto& pair : stateTypes_) {
        auto& stateType = pair.second;
        auto const& state = *stateType.activeStateReference;
        if (state.cycle <= 0) {
            // Mods use zero (and occasionally negative) cycles to hold frame 0, as upstream
            // silently did. Keep non-transition states static without dividing by the cycle or
            // running fmod on a zero modulus; a zero-duration transition still advances on the
            // next update, matching the authored intent.
            stateType.activeState.timer = 0.0f;
            stateType.previousTimer = stateType.timerAdvance = 0;
            if (state.animationMode == Transition && dt > 0) {
                auto next = stateType.states.get(state.transitionState);
                if (!next)
                    return std::unexpected(std::move(next.error()));
                stateType.activeState.stateName = state.transitionState;
                stateType.activeStateReference = next->get();
                stateType.activeStateDirty = true;
            }
            continue;
        }

        stateType.previousTimer = stateType.activeState.timer;
        stateType.timerAdvance = dt;
        stateType.activeState.timer += dt;
        if (stateType.activeState.timer > state.cycle) {
            if (state.animationMode == End) {
                stateType.activeState.timer = state.cycle;
            } else if (state.animationMode == Loop) {
                stateType.activeState.timer = std::fmod(stateType.activeState.timer, state.cycle);
            } else if (state.animationMode == Transition) {
                auto next = stateType.states.find(state.transitionState);
                stateType.activeState.stateName = state.transitionState;
                stateType.activeState.timer = 0.0f;
                stateType.activeStateReference = next->second;
                stateType.previousTimer = stateType.timerAdvance = 0;
            }
        }

        stateType.activeStateDirty = true;
    }

    invalidate_logical_parts_();
    return {};
}

struct FinishedAnimationCursor {
    std::reference_wrapper<String const> name;
    std::reference_wrapper<std::shared_ptr<AnimatedPartSet::State const> const> definition;
    float timer;
};

static std::expected<FinishedAnimationCursor, StarException>
finish_cursor(AnimatedPartSet::StateType const& type) {
    FinishedAnimationCursor cursor{std::cref(type.activeState.stateName),
                                   std::cref(type.activeStateReference), type.activeState.timer};
    auto remaining = type.states.size();
    while (cursor.definition.get()->animationMode == AnimatedPartSet::Transition) {
        if (remaining-- == 0)
            return std::unexpected(AnimatedPartSetException("Cyclic animation transition"));
        auto const& name = cursor.definition.get()->transitionState;
        auto next = type.states.get(name);
        if (!next)
            return std::unexpected(std::move(next.error()));
        cursor = {std::cref(name), *next, 0};
    }
    if (cursor.definition.get()->animationMode == AnimatedPartSet::End)
        cursor.timer = std::max(cursor.definition.get()->cycle, 0.0f);
    return cursor;
}

static void publish_finished_cursor(AnimatedPartSet::StateType& type,
                                    FinishedAnimationCursor const& cursor) {
    type.activeState.stateName = cursor.name.get();
    type.activeStateReference = cursor.definition.get();
    type.activeState.timer = type.previousTimer = cursor.timer;
    type.timerAdvance = 0;
    type.activeStateDirty = true;
}

std::expected<void, StarException> AnimatedPartSet::stage_finished_states_(Sample& sample) const {
    sample.logicalReset = true;
    invalidate_sample_parts_(sample);
    for (auto& part : sample.parts)
        part.propertiesValid = false;
    for (auto const& [name, type] : stateTypes_) {
        auto finished = finish_cursor(type);
        if (!finished)
            return std::unexpected(std::move(finished.error()));
        auto& cache = sample.states[type.presentationIndex];
        cache.state.stateTypeName = name;
        cache.state.stateName = finished->name.get();
        cache.state.reverse = type.activeState.reverse;
        cache.state.timer = finished->timer;
        cache.overrideState = finished->definition.get();
        cache.initialized = true;
    }
    return {};
}

void AnimatedPartSet::commit_finished_states_(Sample const& sample) {
    for (auto& [name, type] : stateTypes_) {
        auto const& cache = sample.states[type.presentationIndex];
        type.activeState.reverse = cache.state.reverse;
        publish_finished_cursor(type, {std::cref(cache.state.stateName),
                                       std::cref(cache.overrideState), cache.state.timer});
    }
    invalidate_logical_parts_();
}

std::expected<void, StarException> AnimatedPartSet::finish_animations() {
    std::vector<FinishedAnimationCursor> cursors;
    cursors.reserve(stateTypes_.size());
    for (auto const& [name, type] : stateTypes_) {
        auto finished = finish_cursor(type);
        if (!finished)
            return std::unexpected(std::move(finished.error()));
        cursors.push_back(*finished);
    }

    auto cursor = cursors.begin();
    for (auto& [name, type] : stateTypes_)
        publish_finished_cursor(type, *cursor++);

    invalidate_logical_parts_();
    return {};
}

std::expected<AnimatedPartSet::AnimationMode, StarException>
AnimatedPartSet::string_to_animation_mode_(String const& string) {
    auto end = string.equals("end", String::CaseInsensitive);
    if (!end)
        return std::unexpected(std::move(end.error()));
    if (*end)
        return End;
    auto loop = string.equals("loop", String::CaseInsensitive);
    if (!loop)
        return std::unexpected(std::move(loop.error()));
    if (*loop)
        return Loop;
    auto transition = string.equals("transition", String::CaseInsensitive);
    if (!transition)
        return std::unexpected(std::move(transition.error()));
    if (*transition)
        return Transition;
    return std::unexpected(
        AnimatedPartSetException(Star::format("No such AnimationMode '{}'", string)));
}

static std::expected<void, StarException>
compose_frame_properties(JsonObject& current, JsonObject& next, JsonObject const& base,
                         JsonObject const& overrides, JsonObject const& frames, unsigned frame,
                         unsigned nextFrame) {
    current = base;
    current.merge(overrides, true);
    if (frame != nextFrame)
        next = current;
    for (auto const& [name, values] : frames) {
        auto size = values.size();
        if (!size)
            return std::unexpected(std::move(size.error()));
        if (frame < *size) {
            auto value = values.get(frame);
            if (!value)
                return std::unexpected(std::move(value.error()));
            current[name] = std::move(*value);
        }
        if (frame != nextFrame && nextFrame < *size) {
            auto value = values.get(nextFrame);
            if (!value)
                return std::unexpected(std::move(value.error()));
            next[name] = std::move(*value);
        }
    }
    if (frame == nextFrame)
        next = current;
    return {};
}

std::expected<void, StarException>
AnimatedPartSet::freshen_active_state_(StateType const& stateType,
                                       std::optional<std::reference_wrapper<Sample>> sample) const {
    auto cache = sample.transform([&](std::reference_wrapper<Sample> view) {
        return std::ref(view.get().states[stateType.presentationIndex]);
    });
    auto& dirty = cache ? cache->get().dirty : stateType.activeStateDirty;
    if (!dirty)
        return {};
    auto& active = cache ? cache->get().state : stateType.activeState;
    auto const& definition = cache && cache->get().overrideState ? cache->get().overrideState
                                                                 : stateType.activeStateReference;
    auto const& state = *definition;
    if (cache && !cache->get().initialized) {
        active.stateTypeName = stateType.activeState.stateTypeName;
        active.stateName = stateType.activeState.stateName;
        active.reverse = stateType.activeState.reverse;
        active.timer = stateType.activeState.timer;
        float interpolation = sample->get().interpolation;
        if (interpolation < 1 && state.cycle > 0) {
            active.timer = stateType.previousTimer + stateType.timerAdvance * interpolation;
            if (state.animationMode == Loop && active.timer > state.cycle)
                active.timer = std::fmod(active.timer, state.cycle);
            else
                active.timer = std::min(active.timer, state.cycle);
        } else if (state.cycle <= 0) {
            active.timer = 0.0f;
        }
        cache->get().initialized = true;
    }

    // Preserve the original float timing calculation, then bound before the integer conversion.
    // Non-positive cycles hold frame 0; upstream divided by the configured value and produced a
    // non-finite progress for these states.
    double progress = state.cycle > 0 ? active.timer / state.cycle * state.frames : 0.0;
    if (!is_finite(progress))
        return std::unexpected(AnimatedPartSetException("Animation frame progress must be finite"));
    unsigned last = state.frames - 1;
    active.frameProgress = std::fmod(progress, 1.0);
    active.frame = animation_frame_index(progress, state.frames);
    if (active.reverse) {
        active.frame = last - active.frame;
        active.nextFrame = active.frame ? active.frame - 1 : state.animationMode == Loop ? last : 0;
    } else {
        active.nextFrame = active.frame < last           ? active.frame + 1
                           : state.animationMode == Loop ? 0
                                                         : last;
    }

    auto& propertyState = cache ? cache->get().propertyState : stateType.propertyState;
    auto& propertyFrame = cache ? cache->get().propertyFrame : stateType.propertyFrame;
    auto& propertyNextFrame = cache ? cache->get().propertyNextFrame : stateType.propertyNextFrame;
    if (propertyState != definition ||
        (!state.stateFrameProperties.empty() &&
         (propertyFrame != active.frame || propertyNextFrame != active.nextFrame))) {
        propertyState.reset();
        auto result =
            compose_frame_properties(active.properties, active.nextProperties,
                                     stateType.stateTypeProperties, state.stateProperties,
                                     state.stateFrameProperties, active.frame, active.nextFrame);
        if (!result)
            return result;
        propertyState = definition;
    }
    propertyFrame = active.frame;
    propertyNextFrame = active.nextFrame;
    dirty = false;
    return {};
}

static std::expected<Mat3F, StarException> apply_transforms(Mat3F mat, Json const& transforms,
                                                            JsonObject const& properties) {
    auto entries = transforms.iterate_array();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    for (auto const& v : *entries) {
        auto action = v.get_string(0);
        if (!action)
            return std::unexpected(std::move(action.error()));
        if (*action == "reset") {
            mat = Mat3F::identity();
        } else if (*action == "translate") {
            auto translation = v.get(1).and_then(json_to_vec2f);
            if (!translation)
                return std::unexpected(std::move(translation.error()));
            mat.translate(*translation);
        } else if (*action == "rotate" || *action == "rotateDegrees" || *action == "scale") {
            auto centerProperty =
                properties.find_ref(*action == "scale" ? std::string_view("scalingCenter")
                                                       : std::string_view("rotationCenter"));
            // Preserve validation of a supplied default even when an explicit center wins.
            if (centerProperty) {
                auto defaultCenter = centerProperty->get().array_ptr();
                if (!defaultCenter)
                    return std::unexpected(std::move(defaultCenter.error()));
            }
            auto centerValue = v.find(2);
            if (!centerValue)
                return std::unexpected(std::move(centerValue.error()));
            std::expected<Vec2F, StarException> center = Vec2F();
            if (*centerValue)
                center = json_to_vec2f((*centerValue)->get());
            else if (centerProperty)
                center = json_to_vec2f(centerProperty->get());
            if (!center)
                return std::unexpected(std::move(center.error()));
            if (*action == "scale") {
                auto scale = v.get(1).and_then(json_to_vec2f);
                if (!scale)
                    return std::unexpected(std::move(scale.error()));
                mat.scale(*scale, *center);
            } else {
                auto angle = v.get_float(1);
                if (!angle)
                    return std::unexpected(std::move(angle.error()));
                mat.rotate(*action == "rotateDegrees" ? *angle * std::numbers::pi / 180 : *angle,
                           *center);
            }
        } else if (*action == "transform") {
            std::array<float, 6> values;
            for (std::size_t i = 0; i < values.size(); ++i) {
                auto value = v.get_float(i + 1);
                if (!value)
                    return std::unexpected(std::move(value.error()));
                values[i] = *value;
            }
            mat = Mat3F(values[0], values[1], values[2], values[3], values[4], values[5], 0, 0, 1) *
                  mat;
        }
    }
    return mat;
}

static std::array<std::uint32_t, 6> pose_key(AnimatedPartSet::AffinePose const& pose) {
    // atan2 distinguishes signed zeros. Compare float representations rather than numeric equality.
    return std::bit_cast<std::array<std::uint32_t, 6>>(
        std::array{pose.xTranslationAnimation, pose.yTranslationAnimation, pose.xScaleAnimation,
                   pose.yScaleAnimation, pose.xShearAnimation, pose.yShearAnimation});
}

static std::expected<AnimatedPartSet::Sample::TransformEndpoints, StarException>
transform_endpoints(AnimatedPartSet::AffinePose const& base,
                    AnimatedPartSet::ActivePartInformation const& part, bool useTransforms) {
    AnimatedPartSet::Sample::TransformEndpoints result{base, base, std::nullopt};
    // Keep the authored components: decomposing an unchanged matrix can perturb an identity scale.
    if (!useTransforms)
        return result;
    auto transforms = part.properties.find_ref("transforms");
    if (!transforms)
        return result;
    auto matrix = base.animation_affine_transform();
    auto current = apply_transforms(matrix, transforms->get(), part.properties);
    if (!current)
        return std::unexpected(std::move(current.error()));
    result.current.set_animation_affine_transform(*current);
    if (auto value = part.properties.find_ref("interpolated")) {
        auto interpolated = value->get().to_bool();
        if (!interpolated)
            return std::unexpected(std::move(interpolated.error()));
        if (*interpolated) {
            if (auto transforms = part.nextProperties.find_ref("transforms")) {
                auto next = apply_transforms(matrix, transforms->get(), part.nextProperties);
                if (!next)
                    return std::unexpected(std::move(next.error()));
                result.next.emplace().set_animation_affine_transform(*next);
            }
        }
    }
    return result;
}

static void apply_endpoints(AnimatedPartSet::AffinePose& pose,
                            AnimatedPartSet::Sample::TransformEndpoints const& endpoints,
                            float progress) {
    auto const& current = endpoints.current;
    if (!endpoints.next) {
        pose = current;
        return;
    }
    auto const& next = *endpoints.next;
    pose.xTranslationAnimation =
        lerp(progress, current.xTranslationAnimation, next.xTranslationAnimation);
    pose.yTranslationAnimation =
        lerp(progress, current.yTranslationAnimation, next.yTranslationAnimation);
    pose.xScaleAnimation = lerp(progress, current.xScaleAnimation, next.xScaleAnimation);
    pose.yScaleAnimation = lerp(progress, current.yScaleAnimation, next.yScaleAnimation);
    pose.xShearAnimation = angle_lerp(progress, current.xShearAnimation, next.xShearAnimation);
    pose.yShearAnimation = angle_lerp(progress, current.yShearAnimation, next.yShearAnimation);
}

std::expected<void, StarException>
AnimatedPartSet::freshen_active_part_(Part const& part,
                                      std::optional<std::reference_wrapper<Sample>> sample) const {
    auto cache = sample.transform([&](std::reference_wrapper<Sample> view) {
        return std::ref(view.get().parts[part.presentationIndex]);
    });
    if (cache ? cache->get().generation == sample->get().partGeneration : !part.activePartDirty)
        return {};
    auto& active = cache ? cache->get().part : part.activePart;
    if (!cache)
        part.activePartBasePose = active;
    bool logicalReset = sample && sample->get().logicalReset;
    AffinePose const& base = cache && (logicalReset || part.activePartDirty)
                                 ? static_cast<AffinePose const&>(part.activePart)
                                 : part.activePartBasePose;

    struct Selection {
        ActiveStateInformation const& state;
        PartState const& partState;
        std::shared_ptr<State const> const& definition;
    };
    std::optional<Selection> selected;
    // Resolve only enabled types with a part-state table, in priority order.
    if (!part.partStates.empty()) {
        for (auto const& [name, type] : stateTypes_) {
            if (!type.enabled)
                continue;
            auto matches = part.partStates.find_ref(name);
            if (!matches)
                continue;
            auto state = resolve_state_(type, sample);
            if (!state)
                return std::unexpected(std::move(state.error()));
            if (auto match = matches->get().find_ref(state->get().stateName)) {
                auto const& definition =
                    sample ? sample->get().states[type.presentationIndex].propertyState
                           : type.activeStateReference;
                selected.emplace(state->get(), match->get(), definition);
                break;
            }
        }
    }

    unsigned frame = selected ? selected->state.frame : 0;
    unsigned nextFrame = selected ? selected->state.nextFrame : 0;
    // An image may use <frame> even when neither property table varies by
    // frame. Refresh the cursor in that case, not the maps and endpoints.
    bool compose =
        !cache || !cache->get().propertiesValid || mutablePartsExposed_ ||
        (selected ? cache->get().state != selected->definition : bool(cache->get().state)) ||
        (selected && (cache->get().frame != frame || cache->get().nextFrame != nextFrame) &&
         (!selected->partState.partStateFrameProperties.empty() ||
          !selected->definition->stateFrameProperties.empty()));
    if (compose) {
        if (cache)
            cache->get().propertiesValid = false;
        if (selected) {
            active.activeState = selected->state;
            auto result = compose_frame_properties(active.properties, active.nextProperties,
                                                   part.partProperties,
                                                   selected->partState.partStateProperties,
                                                   selected->partState.partStateFrameProperties,
                                                   frame, nextFrame);
            if (!result)
                return result;
        } else {
            active.activeState.reset();
            active.properties = part.partProperties;
            active.nextProperties = part.partProperties;
        }
    } else if (selected) {
        active.activeState->timer = selected->state.timer;
        active.activeState->frame = frame;
        active.activeState->nextFrame = nextFrame;
        active.activeState->frameProgress = selected->state.frameProgress;
        active.activeState->reverse = selected->state.reverse;
    }

    float progress = selected ? selected->state.frameProgress : 1;
    if (!compose && pose_key(base) == pose_key(cache->get().transforms.base)) {
        apply_endpoints(active, cache->get().transforms, progress);
    } else {
        if (cache)
            cache->get().propertiesValid = false;
        auto endpoints = transform_endpoints(base, active, version() > 0);
        if (!endpoints)
            return std::unexpected(std::move(endpoints.error()));
        apply_endpoints(active, *endpoints, progress);
        // A retained parts() reference can mutate any definition between prepares.
        // Only immutable, fully validated property/transform pairs are reusable.
        if (cache && !mutablePartsExposed_) {
            auto& entry = cache->get();
            entry.transforms = std::move(*endpoints);
            if (compose) {
                if (selected)
                    entry.state = selected->definition;
                else
                    entry.state.reset();
            }
            entry.propertiesValid = true;
        }
    }
    if (cache) {
        cache->get().frame = frame;
        cache->get().nextFrame = nextFrame;
        cache->get().generation = sample->get().partGeneration;
    } else {
        part.activePartDirty = false;
    }
    return {};
}

void AnimatedPartSet::AffinePose::set_animation_affine_transform(Mat3F const& matrix) {
    xTranslationAnimation = matrix[0][2];
    yTranslationAnimation = matrix[1][2];
    xScaleAnimation = std::sqrt(square(matrix[0][0]) + square(matrix[0][1]));
    yScaleAnimation = std::sqrt(square(matrix[1][0]) + square(matrix[1][1]));
    xShearAnimation = std::atan2(matrix[0][1], matrix[0][0]);
    yShearAnimation = std::atan2(matrix[1][0], matrix[1][1]);
}

Mat3F AnimatedPartSet::AffinePose::animation_affine_transform() const {
    return Mat3F(xScaleAnimation * std::cos(xShearAnimation),
                 xScaleAnimation * std::sin(xShearAnimation), xTranslationAnimation,
                 yScaleAnimation * std::sin(yShearAnimation),
                 yScaleAnimation * std::cos(yShearAnimation), yTranslationAnimation, 0, 0, 1);
}

std::uint8_t AnimatedPartSet::version() const {
    return animatorVersion_;
}

static std::expected<Json, StarException> frame_property(JsonObject const& frames,
                                                         JsonObject const& overrides,
                                                         JsonObject const& base, String const& key,
                                                         int frame) {
    if (auto property = frames.find_ref(key)) {
        auto size = property->get().size();
        if (!size)
            return std::unexpected(std::move(size.error()));
        if (frame >= 0 && static_cast<std::size_t>(frame) < *size)
            return property->get().get(frame);
    }
    if (auto value = overrides.find_ref(key))
        return value->get();
    if (auto value = base.find_ref(key))
        return value->get();
    return Json();
}

std::expected<Json, StarException>
AnimatedPartSet::get_state_frame_property(String const& typeName, String const& propertyName,
                                          String const& stateName, int frame) const {
    auto type = stateTypes_.get(typeName);
    if (!type)
        return std::unexpected(std::move(type.error()));
    auto state = type->get().states.get(stateName);
    if (!state)
        return std::unexpected(std::move(state.error()));
    return frame_property(state->get()->stateFrameProperties, state->get()->stateProperties,
                          type->get().stateTypeProperties, propertyName, frame);
}

std::expected<Json, StarException>
AnimatedPartSet::get_part_state_frame_property(String const& partName, String const& propertyName,
                                               String const& typeName, String const& stateName,
                                               int frame) const {
    auto part = parts_.get(partName);
    if (!part)
        return std::unexpected(std::move(part.error()));
    auto type = part->get().partStates.get(typeName);
    if (!type)
        return std::unexpected(std::move(type.error()));
    auto state = type->get().get(stateName);
    if (!state)
        return std::unexpected(std::move(state.error()));
    return frame_property(state->get().partStateFrameProperties, state->get().partStateProperties,
                          part->get().partProperties, propertyName, frame);
}

}  // namespace Star
