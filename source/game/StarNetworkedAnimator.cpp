import star.json;
import star.json_codec;
import star.json_extra;
import star.interpolation;
import star.random;
import star.periodic_function;
import star.ordered_map;
import star.matrix3;
import star.string;
import star.data_stream;
import star.poly;
import star.color;
import star.list;
import star.rect;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.bi_map;
import star.vector;
import star.audio;
import star.map;
import star.set;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.format;
import star.lexical_cast;
import star.data_stream_extra;
import star.game_types;
import star.net_element_containers;

import star.animated_part_set;
import star.event_isolation;
import star.fault_isolation;
import star.drawable;
import star.animation;
import star.particle;
import star.mixer;
import star.light_source;
import star.networked_animator;
import star.asset_source;
import star.assets;
import star.image_metadata_database;
import star.root_base;
import star.configuration;
import star.root;

import star.particle_database;

import star.math_common;
import star.algorithm;
namespace Star {

namespace {
Mat3F sample_affine(float alpha, Mat3F const& previous, Mat3F const& current) {
    if (alpha <= 0)
        return previous;
    if (alpha >= 1)
        return current;
    float xs = lerp(alpha, std::hypot(previous[0][0], previous[0][1]),
                    std::hypot(current[0][0], current[0][1]));
    float ys = lerp(alpha, std::hypot(previous[1][0], previous[1][1]),
                    std::hypot(current[1][0], current[1][1]));
    float xa = angle_lerp(alpha, std::atan2(previous[0][1], previous[0][0]),
                          std::atan2(current[0][1], current[0][0]));
    float ya = angle_lerp(alpha, std::atan2(previous[1][0], previous[1][1]),
                          std::atan2(current[1][0], current[1][1]));
    return Mat3F(xs * std::cos(xa), xs * std::sin(xa), lerp(alpha, previous[0][2], current[0][2]),
                 ys * std::sin(ya), ys * std::cos(ya), lerp(alpha, previous[1][2], current[1][2]),
                 0, 0, 1);
}
auto gProcessTransforms = [](Mat3F mat, Json const& transforms,
                             JsonObject const& properties) -> std::expected<Mat3F, StarException> {
    auto transformCenter = [&](Json const& action,
                               String const& key) -> std::expected<Vec2F, StarException> {
        auto configured = properties.maybe(key);
        if (!configured)
            return action.get<Vec2F>(2, Vec2F{});
        // The property must be an array even when the action supplies its own center.
        if (auto array = configured->array_ref(); !array)
            return std::unexpected(std::move(array.error()));
        auto center = action.get(2, *configured);
        if (!center)
            return std::unexpected(std::move(center.error()));
        return center->as<Vec2F>();
    };
    auto entries = transforms.iterate_array();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    for (auto const& v : *entries) {
        auto action = v.get<String>(0);
        if (!action)
            return std::unexpected(std::move(action.error()));
        if (*action == "reset") {
            mat = Mat3F::identity();
        } else if (*action == "translate") {
            auto offset = v.get<Vec2F>(1);
            if (!offset)
                return std::unexpected(std::move(offset.error()));
            mat.translate(*offset);
        } else if (*action == "rotate" || *action == "rotateDegrees") {
            auto angle = v.get<float>(1);
            if (!angle)
                return std::unexpected(std::move(angle.error()));
            auto center = transformCenter(v, "rotationCenter");
            if (!center)
                return std::unexpected(std::move(center.error()));
            mat.rotate(*action == "rotate" ? *angle : *angle * std::numbers::pi / 180, *center);
        } else if (*action == "scale") {
            auto scale = v.get<Vec2F>(1);
            if (!scale)
                return std::unexpected(std::move(scale.error()));
            auto center = transformCenter(v, "scalingCenter");
            if (!center)
                return std::unexpected(std::move(center.error()));
            mat.scale(*scale, *center);
        } else if (*action == "transform") {
            auto v1 = v.get<float>(1);
            if (!v1)
                return std::unexpected(std::move(v1.error()));
            auto v2 = v.get<float>(2);
            if (!v2)
                return std::unexpected(std::move(v2.error()));
            auto v3 = v.get<float>(3);
            if (!v3)
                return std::unexpected(std::move(v3.error()));
            auto v4 = v.get<float>(4);
            if (!v4)
                return std::unexpected(std::move(v4.error()));
            auto v5 = v.get<float>(5);
            if (!v5)
                return std::unexpected(std::move(v5.error()));
            auto v6 = v.get<float>(6);
            if (!v6)
                return std::unexpected(std::move(v6.error()));
            mat = Mat3F(*v1, *v2, *v3, *v4, *v5, *v6, 0, 0, 1) * mat;
        }
    }
    return mat;
};
}  // namespace

Mat3F& NetworkedAnimator::Presentation::Group::local_transform(TransformationGroup const& group,
                                                               float interpolation) {
    if (!localTransform) {
        localTransform =
            group.presentationHistory
                ? sample_affine(interpolation, group.previousLocalTransform, group.localTransform)
                : group.localTransform;
    }
    return *localTransform;
}

void NetworkedAnimator::Presentation::invalidate_part_transforms() {
    // Group and state overrides can change any anchored descendant.
    if (++poseGeneration == 0) {
        for (auto& part : partTransforms)
            part.poseGeneration = 0;
        ++poseGeneration;
    }
}

void NetworkedAnimator::Presentation::invalidate_state() {
    invalidate_part_transforms();
    if (++stateGeneration == 0) {
        for (auto& group : groups)
            group.stateGeneration = 0;
        ++stateGeneration;
    }
}

NetworkedAnimator::Presentation& NetworkedAnimator::acquire_presentation_() const {
    for (auto& slot : presentations_) {
        if (!slot.users)
            return slot;
    }
    return presentations_.emplace_back();
}

NetworkedAnimator::Sample::Sample(NetworkedAnimator const& animator, float interpolation)
    : presentation_(animator.acquire_presentation_()),
      animator_(animator),
      interpolation_(std::clamp(interpolation, 0.f, 1.f)) {
    auto& presentation = presentation_.get();
    presentation.portraitFlip.reset();
    animator.animatedParts_.prepare_sample(presentation.parts, interpolation_);
    presentation.partTransforms.resize(presentation.parts.parts.size());
    presentation.groups.resize(animator.transformationGroups_.size());
    presentation.invalidate_state();
    for (auto&& [name, tag] : presentation.tags) {
        tag.active = false;
        tag.script.reset();
    }
    // A light-only view may never use a group. Pose overrides can also replace
    // a local matrix outright, without needing its interpolated starting value.
    for (auto& group : presentation.groups) {
        group.localTransform.reset();
        group.transform.reset();
    }
    presentation.users = 1;
}

NetworkedAnimator::Sample::Sample(Sample const& sample)
    : presentation_(sample.presentation_),
      animator_(sample.animator_),
      interpolation_(sample.interpolation_) {
    ++presentation_.get().users;
}

NetworkedAnimator::Sample::~Sample() {
    auto& presentation = presentation_.get();
    if (--presentation.users == 0) {
        for (auto&& [name, attachment] : presentation.drawables)
            attachment = {};
    }
}

NetworkedAnimator::Sample NetworkedAnimator::sample(float interpolation) const {
    return Sample(*this, interpolation);
}

std::expected<String, StarException> NetworkedAnimator::state(String const& stateType) const {
    return query_state_(stateType, std::nullopt);
}

std::expected<String, StarException>
NetworkedAnimator::Sample::state(String const& stateType) const {
    return animator_.query_state_(stateType, std::cref(*this));
}

std::expected<int, StarException> NetworkedAnimator::state_frame(String const& stateType) const {
    return query_state_frame_(stateType, std::nullopt);
}

std::expected<int, StarException>
NetworkedAnimator::Sample::state_frame(String const& stateType) const {
    return animator_.query_state_frame_(stateType, std::cref(*this));
}

std::expected<int, StarException>
NetworkedAnimator::state_next_frame(String const& stateType) const {
    return query_state_next_frame_(stateType, std::nullopt);
}

std::expected<int, StarException>
NetworkedAnimator::Sample::state_next_frame(String const& stateType) const {
    return animator_.query_state_next_frame_(stateType, std::cref(*this));
}

std::expected<float, StarException>
NetworkedAnimator::state_frame_progress(String const& stateType) const {
    return query_state_frame_progress_(stateType, std::nullopt);
}

std::expected<float, StarException>
NetworkedAnimator::Sample::state_frame_progress(String const& stateType) const {
    return animator_.query_state_frame_progress_(stateType, std::cref(*this));
}

std::expected<float, StarException> NetworkedAnimator::state_timer(String const& stateType) const {
    return query_state_timer_(stateType, std::nullopt);
}

std::expected<float, StarException>
NetworkedAnimator::Sample::state_timer(String const& stateType) const {
    return animator_.query_state_timer_(stateType, std::cref(*this));
}

std::expected<bool, StarException> NetworkedAnimator::state_reverse(String const& stateType) const {
    return query_state_reverse_(stateType, std::nullopt);
}

std::expected<bool, StarException>
NetworkedAnimator::Sample::state_reverse(String const& stateType) const {
    return animator_.query_state_reverse_(stateType, std::cref(*this));
}

std::expected<float, StarException>
NetworkedAnimator::state_cycle(String const& stateType, std::optional<String> state) const {
    return query_state_cycle_(stateType, std::move(state), std::nullopt);
}

std::expected<float, StarException>
NetworkedAnimator::Sample::state_cycle(String const& stateType, std::optional<String> state) const {
    return animator_.query_state_cycle_(stateType, std::move(state), std::cref(*this));
}

std::expected<int, StarException>
NetworkedAnimator::state_frames(String const& stateType, std::optional<String> state) const {
    return query_state_frames_(stateType, std::move(state), std::nullopt);
}

std::expected<int, StarException>
NetworkedAnimator::Sample::state_frames(String const& stateType,
                                        std::optional<String> state) const {
    return animator_.query_state_frames_(stateType, std::move(state), std::cref(*this));
}

std::expected<Json, StarException>
NetworkedAnimator::state_property(String const& stateType, String const& propertyName,
                                  std::optional<String> state, std::optional<int> frame) const {
    return query_state_property_(stateType, propertyName, std::move(state), std::move(frame),
                                 std::nullopt);
}

std::expected<Json, StarException>
NetworkedAnimator::Sample::state_property(String const& stateType, String const& propertyName,
                                          std::optional<String> state,
                                          std::optional<int> frame) const {
    return animator_.query_state_property_(stateType, propertyName, std::move(state),
                                           std::move(frame), std::cref(*this));
}

std::expected<Json, StarException>
NetworkedAnimator::state_next_property(String const& stateType, String const& propertyName) const {
    return query_state_next_property_(stateType, propertyName, std::nullopt);
}

std::expected<Json, StarException>
NetworkedAnimator::Sample::state_next_property(String const& stateType,
                                               String const& propertyName) const {
    return animator_.query_state_next_property_(stateType, propertyName, std::cref(*this));
}

std::expected<Json, StarException>
NetworkedAnimator::part_property(String const& partName, String const& propertyName,
                                 std::optional<String> stateType, std::optional<String> state,
                                 std::optional<int> frame) const {
    return query_part_property_(partName, propertyName, std::move(stateType), std::move(state),
                                std::move(frame), std::nullopt);
}

std::expected<Json, StarException> NetworkedAnimator::Sample::part_property(
    String const& partName, String const& propertyName, std::optional<String> stateType,
    std::optional<String> state, std::optional<int> frame) const {
    return animator_.query_part_property_(partName, propertyName, std::move(stateType),
                                          std::move(state), std::move(frame), std::cref(*this));
}

std::expected<Json, StarException>
NetworkedAnimator::part_next_property(String const& partName, String const& propertyName) const {
    return query_part_next_property_(partName, propertyName, std::nullopt);
}

std::expected<Json, StarException>
NetworkedAnimator::Sample::part_next_property(String const& partName,
                                              String const& propertyName) const {
    return animator_.query_part_next_property_(partName, propertyName, std::cref(*this));
}

std::expected<Mat3F, StarException>
NetworkedAnimator::group_transformation(std::span<String const> groups) const {
    return query_group_transformation_(groups, std::nullopt);
}

std::expected<Mat3F, StarException>
NetworkedAnimator::Sample::group_transformation(std::span<String const> groups) const {
    return animator_.query_group_transformation_(groups, std::cref(*this));
}

std::expected<Mat3F, StarException>
NetworkedAnimator::part_transformation(String const& partName) const {
    return query_part_transformation_(partName, std::nullopt, std::nullopt);
}

std::expected<Mat3F, StarException>
NetworkedAnimator::Sample::part_transformation(String const& partName) const {
    return animator_.query_part_transformation_(partName, std::cref(*this), std::nullopt);
}

std::expected<Mat3F, StarException>
NetworkedAnimator::final_part_transformation(String const& partName) const {
    return query_final_part_transformation_(partName, std::nullopt);
}

std::expected<Mat3F, StarException>
NetworkedAnimator::Sample::final_part_transformation(String const& partName) const {
    return animator_.query_final_part_transformation_(partName, std::cref(*this));
}

std::expected<std::optional<Vec2F>, StarException>
NetworkedAnimator::part_point(String const& partName, String const& propertyName) const {
    return query_part_point_(partName, propertyName, std::nullopt);
}

std::expected<std::optional<Vec2F>, StarException>
NetworkedAnimator::Sample::part_point(String const& partName, String const& propertyName) const {
    return animator_.query_part_point_(partName, propertyName, std::cref(*this));
}

std::expected<std::optional<PolyF>, StarException>
NetworkedAnimator::part_poly(String const& partName, String const& propertyName) const {
    return query_part_poly_(partName, propertyName, std::nullopt);
}

std::expected<std::optional<PolyF>, StarException>
NetworkedAnimator::Sample::part_poly(String const& partName, String const& propertyName) const {
    return animator_.query_part_poly_(partName, propertyName, std::cref(*this));
}

std::expected<String, StarException> NetworkedAnimator::apply_part_tags(String const& partName,
                                                                        String apply) const {
    return query_apply_part_tags_(partName, std::move(apply), std::nullopt);
}

std::expected<String, StarException>
NetworkedAnimator::Sample::apply_part_tags(String const& partName, String apply) const {
    return animator_.query_apply_part_tags_(partName, std::move(apply), std::cref(*this));
}

std::expected<float, StarException>
NetworkedAnimator::current_rotation_angle(String const& rotationGroup) const {
    return query_current_rotation_angle_(rotationGroup, std::nullopt);
}

std::expected<float, StarException>
NetworkedAnimator::Sample::current_rotation_angle(String const& rotationGroup) const {
    return animator_.query_current_rotation_angle_(rotationGroup, std::cref(*this));
}

std::expected<List<Drawable>, StarException>
NetworkedAnimator::drawables(Vec2F const& translate) const {
    return query_drawables_(translate, std::nullopt);
}

std::expected<List<Drawable>, StarException>
NetworkedAnimator::Sample::drawables(Vec2F const& translate) const {
    return animator_.query_drawables_(translate, std::cref(*this));
}

std::expected<List<std::pair<Drawable, float>>, StarException>
NetworkedAnimator::drawables_with_z_level(Vec2F const& translate) const {
    return query_drawables_with_z_level_(translate, std::nullopt);
}

std::expected<List<std::pair<Drawable, float>>, StarException>
NetworkedAnimator::Sample::drawables_with_z_level(Vec2F const& translate) const {
    return animator_.query_drawables_with_z_level_(translate, std::cref(*this));
}

std::expected<List<LightSource>, StarException>
NetworkedAnimator::light_sources(Vec2F const& translate) const {
    List<LightSource> lights;
    if (auto appended = append_light_sources(lights, translate); !appended)
        return std::unexpected(std::move(appended.error()));
    return lights;
}

std::expected<void, StarException>
NetworkedAnimator::append_light_sources(List<LightSource>& lights, Vec2F const& translate) const {
    return append_light_sources_(lights, translate, std::nullopt);
}

std::expected<List<LightSource>, StarException>
NetworkedAnimator::Sample::light_sources(Vec2F const& translate) const {
    List<LightSource> lights;
    if (auto appended = append_light_sources(lights, translate); !appended)
        return std::unexpected(std::move(appended.error()));
    return lights;
}

std::expected<void, StarException>
NetworkedAnimator::Sample::append_light_sources(List<LightSource>& lights,
                                                Vec2F const& translate) const {
    return animator_.append_light_sources_(lights, translate, std::cref(*this));
}

std::expected<bool, StarException>
NetworkedAnimator::Sample::has_state(String const& type, std::optional<String> const& state) const {
    return animator_.has_state(type, state);
}

std::expected<bool, StarException> NetworkedAnimator::Sample::set_local_state(String const& type,
                                                                              String const& state,
                                                                              bool startNew,
                                                                              bool reverse) {
    auto& presentation = presentation_.get();
    auto changed = animator_.animatedParts_.set_presentation_state(type, state, startNew, reverse,
                                                                   presentation.parts);
    if (changed && *changed)
        presentation.invalidate_state();
    return changed;
}

void NetworkedAnimator::Sample::set_local_tag(String name, std::optional<String> value,
                                              AssetRenderPartPtr source) {
    presentation_.get().tags.set(
        std::move(name), {true, std::move(value), std::move(source), ImageScriptScope::current()});
}

void NetworkedAnimator::Sample::set_part_drawables(
    String const& name, std::optional<std::reference_wrapper<List<Drawable> const>> drawables) {
    presentation_.get().drawables.set(name, {true, drawables});
}

std::expected<void, StarException>
NetworkedAnimator::Sample::reset_local_transformation_group(String const& name) {
    auto group = animator_.transformationGroups_.get(name);
    if (!group)
        return std::unexpected(std::move(group.error()));
    presentation_.get().groups[group->get().presentationIndex].localTransform = Mat3F::identity();
    presentation_.get().invalidate_part_transforms();
    return {};
}

std::expected<void, StarException>
NetworkedAnimator::Sample::rotate_local_transformation_group(String const& name, float rotation,
                                                             Vec2F const& center) {
    auto group = animator_.transformationGroups_.get(name);
    if (!group)
        return std::unexpected(std::move(group.error()));
    auto& matrix =
        presentation_.get().groups[group->get().presentationIndex].local_transform(group->get(),
                                                                                   interpolation_);
    matrix = Mat3F::rotation(rotation, center) * matrix;
    presentation_.get().invalidate_part_transforms();
    return {};
}

std::expected<void, StarException>
NetworkedAnimator::Sample::translate_local_transformation_group(String const& name,
                                                                Vec2F const& translation) {
    auto group = animator_.transformationGroups_.get(name);
    if (!group)
        return std::unexpected(std::move(group.error()));
    auto& matrix =
        presentation_.get().groups[group->get().presentationIndex].local_transform(group->get(),
                                                                                   interpolation_);
    matrix = Mat3F::translation(translation) * matrix;
    presentation_.get().invalidate_part_transforms();
    return {};
}

std::expected<Mat3F, StarException>
NetworkedAnimator::Sample::get_local_transformation_group(String const& name) const {
    auto group = animator_.transformationGroups_.get(name);
    if (!group)
        return std::unexpected(std::move(group.error()));
    return presentation_.get()
        .groups[group->get().presentationIndex]
        .local_transform(group->get(), interpolation_);
}

NetworkedAnimator::DynamicTarget::~DynamicTarget() {
    stop_audio();
}

List<std::shared_ptr<AudioInstance>> NetworkedAnimator::DynamicTarget::pull_new_audios() {
    // Position updates normally prune the registries. Event-only consumers can
    // skip them, so also prune when publishing audio without a position update.
    if (!std::exchange(positionedSinceAudioPull_, false) && !pendingAudios_.empty() &&
        !currentAudioBasePositions_.empty())
        clear_finished_audio_();
    for (auto const& audio : pendingAudios_) {
        Vec2F basePosition = audio->position().value_or(Vec2F{});
        currentAudioBasePositions_[audio] = basePosition;
        audio->set_position(position_ + basePosition);
    }
    return std::exchange(pendingAudios_, {});
}

List<Particle> NetworkedAnimator::DynamicTarget::pull_new_particles() {
    for (auto& particle : pendingParticles_)
        particle.position += position_;
    return std::exchange(pendingParticles_, {});
}

void NetworkedAnimator::DynamicTarget::stop_audio() {
    for (auto const& [audio, basePosition] : currentAudioBasePositions_) {
        if (audio->loops() != 0)
            audio->stop();
    }
}

void NetworkedAnimator::DynamicTarget::update_position(Vec2F const& p) {
    clear_finished_audio_();
    positionedSinceAudioPull_ = true;
    position_ = p;
    for (auto const& [audio, basePosition] : currentAudioBasePositions_)
        audio->set_position(basePosition + p);
}

void NetworkedAnimator::DynamicTarget::clear_finished_audio_() {
    Star::erase_if(statePersistentSounds_, [](auto const& pair) {
        auto const& audio = pair.second.audio;
        return audio && audio->finished();
    });

    auto finished = [](std::shared_ptr<AudioInstance> const& audio) { return audio->finished(); };
    Star::erase_if(independentSounds_,
                   [&](std::ranges::range_reference_t<decltype(independentSounds_)> pair) {
                       auto& sounds = pair.second;
                       sounds.erase(std::remove_if(sounds.begin(), sounds.end(), finished),
                                    sounds.end());
                       return sounds.empty();
                   });
    Star::erase_if(currentAudioBasePositions_,
                   [&](std::ranges::range_reference_t<decltype(currentAudioBasePositions_)> pair) {
                       return finished(pair.first);
                   });
}

NetworkedAnimator::NetworkedAnimator(ConstructionKey, Root& root) : root_(root) {
    zoom_.set(1.0f);
    flipped_.set(false);
    flippedRelativeCenterLine_.set(0.0f);
    animationRate_.set(1.0f);
    animatorVersion_ = 0;
}

std::expected<std::shared_ptr<NetworkedAnimator>, StarException>
NetworkedAnimator::create(Root& root, Json config, String relativePath) {
    auto animator = std::make_shared<NetworkedAnimator>(ConstructionKey{}, root);
    auto loaded = animator->load_config_(std::move(config), std::move(relativePath));
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    return animator;
}

std::expected<void, StarException> NetworkedAnimator::load_config_(Json config,
                                                                   String relativePath) {
    auto& root = root_.get();
    if (config.is_null())
        return setup_net_states_();
    String animationAssetPath;
    if (config.type() == Json::Type::String) {
        auto path = config.as<String>();
        if (!path)
            return std::unexpected(std::move(path.error()));
        if (relativePath.empty())
            relativePath = *path;
        auto assets = root.assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        animationAssetPath = AssetPath::relative_to(relativePath, *path);
        auto loaded = (*assets)->json(animationAssetPath);
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        animationOrigin_ = (*assets)->origin(animationAssetPath);
        config = std::move(*loaded);
    } else {
        animationOrigin_ = AssetReferenceScope::current();
        if (relativePath.empty())
            relativePath = "/";
    }
    AssetReferenceScope reference(animationOrigin_);
    auto versionValue = config.get<std::uint64_t>("version", 0);
    if (!versionValue)
        return std::unexpected(std::move(versionValue.error()));
    animatorVersion_ = *versionValue;
    if (version() > 0) {
        auto hasIncludes = config.contains("includes");
        if (!hasIncludes)
            return std::unexpected(std::move(hasIncludes.error()));
        if (*hasIncludes) {
            auto includes = config.get("includes");
            if (!includes)
                return std::unexpected(std::move(includes.error()));
            StringList includeChain;
            auto merged = merge_includes_(root, config, *includes, relativePath, includeChain);
            if (!merged)
                return std::unexpected(std::move(merged.error()));
            config = std::move(*merged);
        }
    }
    auto partsConfig = config.get("animatedParts", JsonObject());
    if (!partsConfig)
        return std::unexpected(std::move(partsConfig.error()));
    auto parts = AnimatedPartSet::create(*partsConfig, version());
    if (!parts) {
        auto error = std::move(parts.error());
        if (!animationAssetPath.empty()) {
            auto assets = root.assets();
            if (assets)
                error = (*assets)->with_asset_context(std::move(error), animationAssetPath,
                                                      "Loading animation");
        }
        return std::unexpected(std::move(error));
    }
    animatedParts_ = std::move(*parts);
    relativePath_ = AssetPath::directory(relativePath);
    auto globalTagDefaultsConfig = config.get("globalTagDefaults", JsonObject());
    if (!globalTagDefaultsConfig)
        return std::unexpected(std::move(globalTagDefaultsConfig.error()));
    auto globalTagDefaultsEntries = globalTagDefaultsConfig->iterate_object();
    if (!globalTagDefaultsEntries)
        return std::unexpected(std::move(globalTagDefaultsEntries.error()));
    for (auto const& pair : *globalTagDefaultsEntries) {
        auto value = pair.second.as<String>();
        if (!value)
            return std::unexpected(std::move(value.error()));
        set_global_tag(pair.first, *value);
    }
    auto partTagDefaultsConfig = config.get("partTagDefaults", JsonObject());
    if (!partTagDefaultsConfig)
        return std::unexpected(std::move(partTagDefaultsConfig.error()));
    auto partTagDefaultsEntries = partTagDefaultsConfig->iterate_object();
    if (!partTagDefaultsEntries)
        return std::unexpected(std::move(partTagDefaultsEntries.error()));
    for (auto const& pair : *partTagDefaultsEntries) {
        auto tags = pair.second.iterate_object();
        if (!tags)
            return std::unexpected(std::move(tags.error()));
        for (auto const& tag : *tags) {
            auto value = tag.second.as<String>();
            if (!value)
                return std::unexpected(std::move(value.error()));
            set_part_tag(pair.first, tag.first, *value);
        }
    }
    auto transformationGroupsConfig = config.get("transformationGroups", JsonObject());
    if (!transformationGroupsConfig)
        return std::unexpected(std::move(transformationGroupsConfig.error()));
    auto transformationGroupsEntries = transformationGroupsConfig->iterate_object();
    if (!transformationGroupsEntries)
        return std::unexpected(std::move(transformationGroupsEntries.error()));
    std::size_t groupIndex = 0;
    for (auto const& pair : *transformationGroupsEntries) {
        auto& tg = transformationGroups_[pair.first];
        tg.presentationIndex = groupIndex++;
        auto interpolated = pair.second.get<bool>("interpolated", false);
        if (!interpolated)
            return std::unexpected(std::move(interpolated.error()));
        tg.interpolated = *interpolated;
        tg.set_affine_transform(Mat3F::identity());
        tg.set_animation_affine_transform(Mat3F::identity());
        tg.set_local_affine_transform(Mat3F::identity());
    }
    auto rotationGroupsConfig = config.get("rotationGroups", JsonObject());
    if (!rotationGroupsConfig)
        return std::unexpected(std::move(rotationGroupsConfig.error()));
    auto rotationGroupsEntries = rotationGroupsConfig->iterate_object();
    if (!rotationGroupsEntries)
        return std::unexpected(std::move(rotationGroupsEntries.error()));
    for (auto const& pair : *rotationGroupsEntries) {
        auto& rotationGroup = rotationGroups_[pair.first];
        auto velocity = pair.second.get<float>("angularVelocity", 0.0f);
        if (!velocity)
            return std::unexpected(std::move(velocity.error()));
        rotationGroup.angularVelocity = std::move(*velocity);
        auto centerJson = pair.second.get("rotationCenter", JsonArray{0, 0});
        if (!centerJson)
            return std::unexpected(std::move(centerJson.error()));
        auto center = centerJson->as<Vec2F>();
        if (!center)
            return std::unexpected(std::move(center.error()));
        rotationGroup.rotationCenter = std::move(*center);
    }
    auto particleEmittersConfig = config.get("particleEmitters", JsonObject());
    if (!particleEmittersConfig)
        return std::unexpected(std::move(particleEmittersConfig.error()));
    auto particleEmittersEntries = particleEmittersConfig->iterate_object();
    if (!particleEmittersEntries)
        return std::unexpected(std::move(particleEmittersEntries.error()));
    auto configureEmitter = [&](ParticleEmitter& emitter, Json const& particleEmitterConfig)
        -> std::expected<std::shared_ptr<JsonArray const>, StarException> {
        auto rate = particleEmitterConfig.get<float>("emissionRate", 1.0f);
        if (!rate)
            return std::unexpected(std::move(rate.error()));
        emitter.emissionRate.set(*rate);
        auto variance = particleEmitterConfig.get<float>("emissionRateVariance", 0.0f);
        if (!variance)
            return std::unexpected(std::move(variance.error()));
        if (!is_finite(*variance) || *variance < 0)
            return std::unexpected(NetworkedAnimatorException("Invalid emissionRateVariance"));
        emitter.emissionRateVariance = *variance;
        RectF offsetRegion = RectF::null();
        auto region = particleEmitterConfig.opt("offsetRegion");
        if (!region)
            return std::unexpected(std::move(region.error()));
        if (*region) {
            auto regionValue = json_decode<RectF>(**region);
            if (!regionValue)
                return std::unexpected(std::move(regionValue.error()));
            offsetRegion = *regionValue;
        }
        emitter.offsetRegion.set(offsetRegion);
        auto anchor = particleEmitterConfig.opt<String>("anchorPart");
        if (!anchor)
            return std::unexpected(std::move(anchor.error()));
        emitter.anchorPart = std::move(*anchor);
        auto groupsJson = particleEmitterConfig.get("transformationGroups", JsonArray());
        if (!groupsJson)
            return std::unexpected(std::move(groupsJson.error()));
        auto groups = groupsJson->as<StringList>();
        if (!groups)
            return std::unexpected(std::move(groups.error()));
        emitter.transformationGroups = std::move(*groups);
        auto rotation = particleEmitterConfig.opt<String>("rotationGroup");
        if (!rotation)
            return std::unexpected(std::move(rotation.error()));
        emitter.rotationGroup = std::move(*rotation);
        auto center = particleEmitterConfig.opt("rotationCenter");
        if (!center)
            return std::unexpected(std::move(center.error()));
        if (*center) {
            auto centerValue = json_decode<Vec2F>(**center);
            if (!centerValue)
                return std::unexpected(std::move(centerValue.error()));
            emitter.rotationCenter = *centerValue;
        }
        auto particlesJson = particleEmitterConfig.get("particles");
        if (!particlesJson)
            return std::unexpected(std::move(particlesJson.error()));
        auto particles = particlesJson->array_ptr();
        if (!particles)
            return std::unexpected(std::move(particles.error()));
        auto burstCount = particleEmitterConfig.get<std::uint64_t>("burstCount", 1);
        if (!burstCount)
            return std::unexpected(std::move(burstCount.error()));
        emitter.burstCount.set(*burstCount);
        auto randomCount = particleEmitterConfig.get<std::uint64_t>("randomSelectCount",
                                                                    (**particles).size());
        if (!randomCount)
            return std::unexpected(std::move(randomCount.error()));
        emitter.randomSelectCount.set(*randomCount);
        auto active = particleEmitterConfig.get<bool>("active", false);
        if (!active)
            return std::unexpected(std::move(active.error()));
        emitter.active.set(*active);

        // The emitter's own references are fixed. Nested part anchors can change by frame.
        if (emitter.anchorPart) {
            if (auto part = animatedParts_.const_parts().get(*emitter.anchorPart); !part)
                return std::unexpected(std::move(part.error()));
        }
        for (auto const& name : emitter.transformationGroups) {
            if (auto group = transformationGroups_.get(name); !group)
                return std::unexpected(std::move(group.error()));
        }
        if (emitter.rotationGroup) {
            if (auto rotation = rotationGroups_.get(*emitter.rotationGroup); !rotation)
                return std::unexpected(std::move(rotation.error()));
        }
        return particles;
    };
    for (auto const& [name, emitterConfig] : *particleEmittersEntries) {
        // Keep all named channels and their net fields, even when locally unusable.
        auto& emitter = particleEmitters_[name];
        auto particles = configureEmitter(emitter, emitterConfig);
        if (!particles) {
            if (auto result = recover_event_error<NetworkedAnimatorException>(
                    root.logger(), "Configuring animator particle emitter",
                    std::move(particles.error())); !result)
                return result;
            emitter.invalidConfig = true;
            continue;
        }
        if ((**particles).empty())
            continue;
        auto database = root.content().get<ParticleDatabase>();
        if (!database)
            return std::unexpected(std::move(database.error()));
        auto readParticle = [&](Json const& particleConfig)
            -> std::expected<ParticleEmitter::ParticleConfig, StarException> {
            auto particle = particleConfig.get("particle");
            if (!particle)
                return std::unexpected(std::move(particle.error()));
            auto creator = (*database)->particle_creator(*particle, relativePath);
            if (!creator)
                return std::unexpected(std::move(creator.error()));
            auto count = particleConfig.get<std::uint64_t>("count", 1);
            if (!count)
                return std::unexpected(std::move(count.error()));
            if (*count > std::numeric_limits<unsigned>::max())
                return std::unexpected(NetworkedAnimatorException("Particle count overflow"));
            auto offset = particleConfig.get<Vec2F>("offset", Vec2F{});
            if (!offset)
                return std::unexpected(std::move(offset.error()));
            auto flip = particleConfig.get<bool>("flip", false);
            if (!flip)
                return std::unexpected(std::move(flip.error()));
            return ParticleEmitter::ParticleConfig{std::move(*creator),
                                                    static_cast<unsigned>(*count), *offset, *flip};
        };
        for (auto const& particleConfig : **particles) {
            auto particle = readParticle(particleConfig);
            if (!particle) {
                if (auto result = recover_event_error<NetworkedAnimatorException>(
                        root.logger(), "Preparing animator particle", std::move(particle.error()));
                    !result)
                    return result;
                continue;
            }
            emitter.particleList.push_back(std::move(*particle));
        }
    }
    auto lightsConfig = config.get("lights", JsonObject());
    if (!lightsConfig)
        return std::unexpected(std::move(lightsConfig.error()));
    auto lightsEntries = lightsConfig->iterate_object();
    if (!lightsEntries)
        return std::unexpected(std::move(lightsEntries.error()));
    for (auto const& pair : *lightsEntries) {
        auto& light = lights_[pair.first];
        auto const& lightConfig = pair.second;
        auto active = lightConfig.get<bool>("active", true);
        if (!active)
            return std::unexpected(std::move(active.error()));
        light.active.set(*active);
        Vec2F lightPosition{};
        auto position = lightConfig.opt("position");
        if (!position)
            return std::unexpected(std::move(position.error()));
        if (*position) {
            auto positionValue = json_decode<Vec2F>(**position);
            if (!positionValue)
                return std::unexpected(std::move(positionValue.error()));
            lightPosition = *positionValue;
        }
        light.xPosition.set(lightPosition[0]);
        light.yPosition.set(lightPosition[1]);
        Color color = Color::PALETTE_WHITE;
        auto colorConfig = lightConfig.opt("color");
        if (!colorConfig)
            return std::unexpected(std::move(colorConfig.error()));
        if (*colorConfig) {
            auto colorConfigValue = json_decode<Color>(**colorConfig);
            if (!colorConfigValue)
                return std::unexpected(std::move(colorConfigValue.error()));
            color = *colorConfigValue;
        }
        light.color.set(color);
        auto anchor = lightConfig.opt<String>("anchorPart");
        if (!anchor)
            return std::unexpected(std::move(anchor.error()));
        light.anchorPart = std::move(*anchor);
        auto groupsJson = lightConfig.get("transformationGroups", JsonArray());
        if (!groupsJson)
            return std::unexpected(std::move(groupsJson.error()));
        auto groups = groupsJson->as<StringList>();
        if (!groups)
            return std::unexpected(std::move(groups.error()));
        light.transformationGroups = std::move(*groups);
        auto rotation = lightConfig.opt<String>("rotationGroup");
        if (!rotation)
            return std::unexpected(std::move(rotation.error()));
        light.rotationGroup = std::move(*rotation);
        auto center = lightConfig.opt("rotationCenter");
        if (!center)
            return std::unexpected(std::move(center.error()));
        if (*center) {
            auto centerValue = json_decode<Vec2F>(**center);
            if (!centerValue)
                return std::unexpected(std::move(centerValue.error()));
            light.rotationCenter = *centerValue;
        }
        auto hasFlicker = lightConfig.contains("flickerPeriod");
        if (!hasFlicker)
            return std::unexpected(std::move(hasFlicker.error()));
        if (*hasFlicker) {
            auto period = lightConfig.get<float>("flickerPeriod");
            if (!period)
                return std::unexpected(std::move(period.error()));
            auto minimum = lightConfig.get<float>("flickerMinIntensity", 0.0);
            if (!minimum)
                return std::unexpected(std::move(minimum.error()));
            auto maximum = lightConfig.get<float>("flickerMaxIntensity", 0.0);
            if (!maximum)
                return std::unexpected(std::move(maximum.error()));
            auto periodVariance = lightConfig.get<float>("flickerPeriodVariance", 0.0);
            if (!periodVariance)
                return std::unexpected(std::move(periodVariance.error()));
            auto intensityVariance = lightConfig.get<float>("flickerIntensityVariance", 0.0);
            if (!intensityVariance)
                return std::unexpected(std::move(intensityVariance.error()));
            auto flicker =
                PeriodicFunction<float>::create(root.random(), *period, *minimum, *maximum,
                                                *periodVariance, *intensityVariance);
            if (!flicker)
                return std::unexpected(
                    NetworkedAnimatorException(Star::format("Invalid flicker settings for animator "
                                                            "light '{}'",
                                                            pair.first),
                                               std::move(flicker.error())));
            light.flicker = std::move(*flicker);
        }
        auto angle = lightConfig.get<float>("pointAngle", 0.0f);
        if (!angle)
            return std::unexpected(std::move(angle.error()));
        light.pointAngle.set(*angle * constants::DEGREES_TO_RADIANS);
        auto point = lightConfig.get<bool>("pointLight", false);
        if (!point)
            return std::unexpected(std::move(point.error()));
        light.pointLight = std::move(*point);
        auto beam = lightConfig.get<float>("pointBeam", 0.0f);
        if (!beam)
            return std::unexpected(std::move(beam.error()));
        light.pointBeam = std::move(*beam);
        auto ambience = lightConfig.get<float>("beamAmbience", 0.0f);
        if (!ambience)
            return std::unexpected(std::move(ambience.error()));
        light.beamAmbience = std::move(*ambience);
    }
    auto soundsConfig = config.get("sounds", JsonObject());
    if (!soundsConfig)
        return std::unexpected(std::move(soundsConfig.error()));
    auto soundsEntries = soundsConfig->iterate_object();
    if (!soundsEntries)
        return std::unexpected(std::move(soundsEntries.error()));
    auto configureSound = [](Sound& sound, Json const& soundConfig)
        -> std::expected<std::shared_ptr<JsonArray const>, StarException> {
        if (soundConfig.is_type(Json::Type::Array)) {
            sound.volumeTarget.set(1.0f);
            sound.volumeRampTime.set(0.0f);
            sound.pitchMultiplierTarget.set(1.0f);
            sound.pitchMultiplierRampTime.set(0.0f);
            return soundConfig.array_ptr();
        } else {
            auto range = soundConfig.get<float>("rangeMultiplier", 1.0f);
            if (!range)
                return std::unexpected(std::move(range.error()));
            sound.rangeMultiplier = std::move(*range);
            Vec2F soundPosition{};
            auto position = soundConfig.opt("position");
            if (!position)
                return std::unexpected(std::move(position.error()));
            if (*position) {
                auto positionValue = json_decode<Vec2F>(**position);
                if (!positionValue)
                    return std::unexpected(std::move(positionValue.error()));
                soundPosition = *positionValue;
            }
            sound.xPosition.set(soundPosition[0]);
            sound.yPosition.set(soundPosition[1]);
            auto volume = soundConfig.get<float>("volume", 1.0f);
            if (!volume)
                return std::unexpected(std::move(volume.error()));
            sound.volumeTarget.set(*volume);
            auto volumeRamp = soundConfig.get<float>("volumeRampTime", 0.0f);
            if (!volumeRamp)
                return std::unexpected(std::move(volumeRamp.error()));
            sound.volumeRampTime.set(*volumeRamp);
            auto pitch = soundConfig.get<float>("pitchMultiplier", 1.0f);
            if (!pitch)
                return std::unexpected(std::move(pitch.error()));
            sound.pitchMultiplierTarget.set(*pitch);
            auto pitchRamp = soundConfig.get<float>("pitchMultiplierRampTime", 0.0f);
            if (!pitchRamp)
                return std::unexpected(std::move(pitchRamp.error()));
            sound.pitchMultiplierRampTime.set(*pitchRamp);
            auto poolJson = soundConfig.get("pool", JsonArray());
            if (!poolJson)
                return std::unexpected(std::move(poolJson.error()));
            return poolJson->array_ptr();
        }
    };
    for (auto const& [name, soundConfig] : *soundsEntries) {
        auto& sound = sounds_[name];
        auto pool = configureSound(sound, soundConfig);
        if (!pool) {
            if (auto result = recover_event_error(root.logger(), "Configuring animator sound",
                                                   std::move(pool.error())); !result)
                return result;
            continue;
        }
        StringList paths;
        paths.reserve((**pool).size());
        for (auto const& value : **pool) {
            auto path = value.string_ref();
            if (!path) {
                if (auto result = recover_event_error(root.logger(), "Reading animator sound pool",
                                                       std::move(path.error())); !result)
                    return result;
                continue;
            }
            paths.push_back(AssetPath::relative_to(relativePath_, path->get()));
        }
        sound.soundPool.set(std::move(paths));
    }
    auto effectsConfig = config.get("effects", JsonObject());
    if (!effectsConfig)
        return std::unexpected(std::move(effectsConfig.error()));
    auto effectsEntries = effectsConfig->iterate_object();
    if (!effectsEntries)
        return std::unexpected(std::move(effectsEntries.error()));
    for (auto const& pair : *effectsEntries) {
        auto& effect = effects_[pair.first];
        auto type = pair.second.get<String>("type");
        if (!type)
            return std::unexpected(std::move(type.error()));
        effect.type = std::move(*type);
        auto time = pair.second.get<float>("time", 0.0f);
        if (!time)
            return std::unexpected(std::move(time.error()));
        effect.time = std::move(*time);
        auto directives = pair.second.get<String>("directives");
        if (!directives)
            return std::unexpected(std::move(directives.error()));
        effect.directives = *directives;
    }
    transformationGroups_.sort_by_key();
    rotationGroups_.sort_by_key();
    particleEmitters_.sort_by_key();
    lights_.sort_by_key();
    sounds_.sort_by_key();
    effects_.sort_by_key();
    for (auto const& [name, type] : animatedParts_.stateTypes_)
        stateInfo_[name].wasUpdated = true;
    stateInfo_.sort_by_key();
    return setup_net_states_();
}

std::expected<std::shared_ptr<NetworkedAnimator>, StarException>
NetworkedAnimator::create(Root& root) {
    auto result = std::make_shared<NetworkedAnimator>(ConstructionKey{}, root);
    auto registered = result->setup_net_states_();
    if (!registered)
        return std::unexpected(std::move(registered.error()));
    return result;
}

std::expected<std::shared_ptr<NetworkedAnimator>, StarException>
NetworkedAnimator::create(NetworkedAnimator const& animator) {
    auto result = std::make_shared<NetworkedAnimator>(ConstructionKey{}, animator.root_.get());
    result->relativePath_ = animator.relativePath_;
    result->animationOrigin_ = animator.animationOrigin_;
    result->animatedParts_ = animator.animatedParts_;
    result->stateInfo_ = animator.stateInfo_;
    result->transformationGroups_ = animator.transformationGroups_;
    result->rotationGroups_ = animator.rotationGroups_;
    result->particleEmitters_ = animator.particleEmitters_;
    result->lights_ = animator.lights_;
    result->sounds_ = animator.sounds_;
    result->effects_ = animator.effects_;
    result->processingDirectives_ = animator.processingDirectives_;
    result->zoom_ = animator.zoom_;
    result->flipped_ = animator.flipped_;
    result->flippedRelativeCenterLine_ = animator.flippedRelativeCenterLine_;
    result->animationRate_ = animator.animationRate_;
    result->globalTags_ = animator.globalTags_;
    result->partTags_ = animator.partTags_;
    result->cachedPartDrawables_ = animator.cachedPartDrawables_;
    result->partDrawables_ = animator.partDrawables_;
    result->localTags_ = animator.localTags_;
    result->animatorVersion_ = animator.animatorVersion_;
    auto registered = result->setup_net_states_();
    if (!registered)
        return std::unexpected(std::move(registered.error()));

    return result;
}

StringList NetworkedAnimator::state_types() const {
    return animatedParts_.state_types();
}

std::expected<StringList, StarException> NetworkedAnimator::states(String const& stateType) const {
    return animatedParts_.states(stateType);
}

std::expected<bool, StarException> NetworkedAnimator::set_state(String const& stateType,
                                                                String const& state, bool startNew,
                                                                bool reverse) {
    auto changed = animatedParts_.set_active_state(stateType, state, startNew, reverse);
    if (!changed)
        return std::unexpected(std::move(changed.error()));
    if (*changed) {
        stateInfo_[stateType].wasUpdated = true;
        stateInfo_[stateType].startedEvent.trigger();
        return true;
    }
    return false;
}

std::expected<bool, StarException> NetworkedAnimator::set_local_state(String const& stateType,
                                                                      String const& state,
                                                                      bool startNew, bool reverse) {
    return animatedParts_.set_active_state(stateType, state, startNew, reverse);
}

std::expected<void, StarException>
NetworkedAnimator::validate_local_state(String const& type, String const& state) const {
    auto target = animatedParts_.get_state(type, state);
    if (!target)
        return std::unexpected(std::move(target.error()));
    return {};
}

std::expected<String, StarException> NetworkedAnimator::query_state_(String const& stateType,
                                                                     SampleView sample) const {
    auto state =
        sample ? animatedParts_.active_state(stateType, sample->get().presentation_.get().parts)
               : animatedParts_.active_state(stateType);
    if (!state)
        return std::unexpected(std::move(state.error()));
    return state->get().stateName;
}
std::expected<int, StarException> NetworkedAnimator::query_state_frame_(String const& stateType,
                                                                        SampleView sample) const {
    auto state =
        sample ? animatedParts_.active_state(stateType, sample->get().presentation_.get().parts)
               : animatedParts_.active_state(stateType);
    if (!state)
        return std::unexpected(std::move(state.error()));
    return state->get().frame;
}
std::expected<int, StarException>
NetworkedAnimator::query_state_next_frame_(String const& stateType, SampleView sample) const {
    auto state =
        sample ? animatedParts_.active_state(stateType, sample->get().presentation_.get().parts)
               : animatedParts_.active_state(stateType);
    if (!state)
        return std::unexpected(std::move(state.error()));
    return state->get().nextFrame;
}
std::expected<float, StarException>
NetworkedAnimator::query_state_frame_progress_(String const& stateType, SampleView sample) const {
    auto state =
        sample ? animatedParts_.active_state(stateType, sample->get().presentation_.get().parts)
               : animatedParts_.active_state(stateType);
    if (!state)
        return std::unexpected(std::move(state.error()));
    return state->get().frameProgress;
}
std::expected<float, StarException> NetworkedAnimator::query_state_timer_(String const& stateType,
                                                                          SampleView sample) const {
    auto state =
        sample ? animatedParts_.active_state(stateType, sample->get().presentation_.get().parts)
               : animatedParts_.active_state(stateType);
    if (!state)
        return std::unexpected(std::move(state.error()));
    return state->get().timer;
}
std::expected<bool, StarException>
NetworkedAnimator::query_state_reverse_(String const& stateType, SampleView sample) const {
    auto state =
        sample ? animatedParts_.active_state(stateType, sample->get().presentation_.get().parts)
               : animatedParts_.active_state(stateType);
    if (!state)
        return std::unexpected(std::move(state.error()));
    return state->get().reverse;
}

std::expected<float, StarException>
NetworkedAnimator::query_state_cycle_(String const& stateType, std::optional<String> state,
                                      SampleView sample) const {
    auto active =
        sample ? animatedParts_.active_state(stateType, sample->get().presentation_.get().parts)
               : animatedParts_.active_state(stateType);
    if (!active)
        return std::unexpected(std::move(active.error()));
    auto selected = animatedParts_.get_state(stateType, state ? *state : active->get().stateName);
    if (!selected)
        return std::unexpected(std::move(selected.error()));
    return selected->get().cycle;
}
std::expected<int, StarException>
NetworkedAnimator::query_state_frames_(String const& stateType, std::optional<String> state,
                                       SampleView sample) const {
    auto active =
        sample ? animatedParts_.active_state(stateType, sample->get().presentation_.get().parts)
               : animatedParts_.active_state(stateType);
    if (!active)
        return std::unexpected(std::move(active.error()));
    auto selected = animatedParts_.get_state(stateType, state ? *state : active->get().stateName);
    if (!selected)
        return std::unexpected(std::move(selected.error()));
    return selected->get().frames;
}

std::expected<bool, StarException>
NetworkedAnimator::has_state(String const& stateType, std::optional<String> const& state) const {
    auto contains = animatedParts_.state_types().contains(stateType);
    if (!contains)
        return std::unexpected(std::move(contains.error()));
    if (!*contains)
        return false;
    if (state) {
        auto states = animatedParts_.states(stateType);
        if (!states)
            return std::unexpected(std::move(states.error()));
        return states->contains(*state);
    }
    return true;
}

StringMap<AnimatedPartSet::Part> const& NetworkedAnimator::const_parts() const {
    return animatedParts_.const_parts();
}

StringMap<AnimatedPartSet::Part>& NetworkedAnimator::parts() {
    return animatedParts_.parts();
}

StringList NetworkedAnimator::part_names() const {
    return animatedParts_.part_names();
}

std::expected<Json, StarException>
NetworkedAnimator::query_state_property_(String const& stateType, String const& propertyName,
                                         std::optional<String> state, std::optional<int> frame,
                                         SampleView sample) const {
    if (state) {
        if (!frame)
            return std::unexpected(NetworkedAnimatorException("State property requires a frame"));
        return animatedParts_.get_state_frame_property(stateType, propertyName, *state, *frame);
    }
    auto active =
        sample ? animatedParts_.active_state(stateType, sample->get().presentation_.get().parts)
               : animatedParts_.active_state(stateType);
    if (!active)
        return std::unexpected(std::move(active.error()));
    return active->get().properties.value(propertyName);
}
std::expected<Json, StarException>
NetworkedAnimator::query_state_next_property_(String const& stateType, String const& propertyName,
                                              SampleView sample) const {
    auto active =
        sample ? animatedParts_.active_state(stateType, sample->get().presentation_.get().parts)
               : animatedParts_.active_state(stateType);
    if (!active)
        return std::unexpected(std::move(active.error()));
    return active->get().nextProperties.value(propertyName);
}

std::expected<Json, StarException> NetworkedAnimator::query_part_property_(
    String const& partName, String const& propertyName, std::optional<String> stateType,
    std::optional<String> state, std::optional<int> frame, SampleView sample) const {
    if (stateType) {
        if (!state || !frame)
            return std::unexpected(
                NetworkedAnimatorException("Part state property requires a state and frame"));
        return animatedParts_.get_part_state_frame_property(partName, propertyName, *stateType,
                                                            *state, *frame);
    }
    auto active =
        sample ? animatedParts_.active_part(partName, sample->get().presentation_.get().parts)
               : animatedParts_.active_part(partName);
    if (!active)
        return std::unexpected(std::move(active.error()));
    return active->get().properties.value(propertyName);
}
std::expected<Json, StarException>
NetworkedAnimator::query_part_next_property_(String const& partName, String const& propertyName,
                                             SampleView sample) const {
    auto active =
        sample ? animatedParts_.active_part(partName, sample->get().presentation_.get().parts)
               : animatedParts_.active_part(partName);
    if (!active)
        return std::unexpected(std::move(active.error()));
    return active->get().nextProperties.value(propertyName);
}

Mat3F NetworkedAnimator::global_transformation() const {
    return global_transformation_(flipped_.get(), flippedRelativeCenterLine_.get());
}

Mat3F NetworkedAnimator::global_transformation_(bool flipped, float center) const {
    Mat3F transformation = Mat3F::scaling(zoom_.get());
    if (flipped)
        transformation = Mat3F::scaling(Vec2F(-1, 1), Vec2F(center, 0)) * transformation;
    return transformation;
}

std::expected<Mat3F, StarException>
NetworkedAnimator::animation_group_transformation_(String const& name,
                                                   TransformationGroup const& group,
                                                   Mat3F const& base, SampleView sample) const {
    auto parts =
        sample.transform([](auto view) { return std::ref(view.get().presentation_.get().parts); });
    for (auto const& [stateType, type] : animatedParts_.stateTypes_) {
        auto state = animatedParts_.resolve_state_(type, parts);
        if (!state)
            return std::unexpected(std::move(state.error()));
        auto const& active = state->get();
        if (auto transforms = active.properties.find_ref(name)) {
            auto matrix = gProcessTransforms(base, transforms->get(), active.properties);
            if (!matrix)
                return std::unexpected(std::move(matrix.error()));
            if (group.interpolated) {
                if (auto next = active.nextProperties.find_ref(name)) {
                    auto nextMatrix = gProcessTransforms(base, next->get(), active.nextProperties);
                    if (!nextMatrix)
                        return std::unexpected(std::move(nextMatrix.error()));
                    return sample_affine(active.frameProgress, *matrix, *nextMatrix);
                }
            }
            return matrix;
        }
    }
    return base;
}

namespace {
// Check all names before resolving any group. The caller retains the JSON
// array for the entire lifetime of the borrowed names.
std::expected<void, StarException> read_groups(Json const& value, auto& groups) {
    auto entries = value.array_ref();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    groups.reserve(entries->get().size());
    for (auto const& entry : entries->get()) {
        auto name = entry.string_ref();
        if (!name)
            return std::unexpected(std::move(name.error()));
        groups.push_back(*name);
    }
    return {};
}
}  // namespace

template <typename Groups>
std::expected<Mat3F, StarException>
NetworkedAnimator::query_group_transformation_(Groups const& groups, SampleView sample) const {
    auto mat = Mat3F::identity();
    for (String const& name : groups) {
        auto group = transformationGroups_.get(name);
        if (!group)
            return std::unexpected(std::move(group.error()));
        auto const& value = group->get();
        if (sample) {
            auto& presentation = sample->get().presentation_.get();
            auto& cache = presentation.groups[value.presentationIndex];
            if (cache.stateGeneration != presentation.stateGeneration) {
                if (presentation.parts.logicalReset || presentation.portraitFlip) {
                    cache.animationTransform = value.animation_affine_transform();
                } else {
                    auto sampled =
                        animation_group_transformation_(name, value, value.animationBaseTransform,
                                                        sample);
                    if (!sampled)
                        return std::unexpected(std::move(sampled.error()));
                    cache.animationTransform = *sampled;
                }
                cache.stateGeneration = presentation.stateGeneration;
            }
            auto alpha = sample->get().interpolation();
            if (!cache.transform) {
                auto current = value.affine_transform();
                cache.transform = value.presentationHistory
                                      ? sample_affine(alpha, value.previousTransform, current)
                                      : current;
            }
            mat = *cache.transform * cache.local_transform(value, alpha) *
                  cache.animationTransform * mat;
        } else {
            mat = value.affine_transform() * value.local_affine_transform() *
                  value.animation_affine_transform() * mat;
        }
    }
    return mat;
}

std::expected<Mat3F, StarException> NetworkedAnimator::query_part_transformation_(
    String const& partName, SampleView sample,
    std::optional<std::reference_wrapper<AnchorPath const>> path) const {
    auto definition = animatedParts_.const_parts().get(partName);
    if (!definition)
        return std::unexpected(std::move(definition.error()));
    auto const& entry = definition->get();
    std::optional<std::reference_wrapper<Presentation::PartTransform>> cache;
    if (sample) {
        auto& presentation = sample->get().presentation_.get();
        if (entry.presentationIndex >= presentation.partTransforms.size())
            return std::unexpected(AnimatedPartSetException("Invalid animation part index"));
        auto& cached = presentation.partTransforms[entry.presentationIndex];
        if (cached.poseGeneration == presentation.poseGeneration)
            return cached.transform;
        cache = std::ref(cached);
    }
    for (auto ancestor = path; ancestor; ancestor = ancestor->get().parent) {
        if (ancestor->get().name == partName) {
            StringList names;
            for (; path; path = path->get().parent)
                names.push_back(path->get().name);
            std::reverse(names.begin(), names.end());
            return std::unexpected(
                NetworkedAnimatorException::format("Animation anchorPart cycle: {} -> {}",
                                                   names.join(" -> "), partName));
        }
    }

    auto active = sample
                      ? animatedParts_.active_part(entry, sample->get().presentation_.get().parts)
                      : animatedParts_.active_part(entry);
    if (!active)
        return std::unexpected(std::move(active.error()));
    auto const& part = active->get();
    Mat3F transformation = Mat3F::identity();
    if (auto offsetJson = part.properties.find_ref("offset");
        offsetJson && !offsetJson->get().is_null()) {
        auto offset = json_decode<Vec2F>(offsetJson->get());
        if (!offset)
            return std::unexpected(std::move(offset.error()));
        transformation = Mat3F::translation(*offset) * transformation;
    }
    transformation = part.animation_affine_transform() * transformation;
    auto groupTransform = Mat3F::identity();
    if (auto groupsJson = part.properties.find_ref("transformationGroups")) {
        SmallList<std::reference_wrapper<String const>, 4> groups;
        if (auto read = read_groups(groupsJson->get(), groups); !read)
            return std::unexpected(std::move(read.error()));
        auto group = query_group_transformation_(groups, sample);
        if (!group)
            return std::unexpected(std::move(group.error()));
        groupTransform = *group;
    }
    transformation = groupTransform * transformation;
    if (auto rotationJson = part.properties.find_ref("rotationGroup");
        rotationJson && !rotationJson->get().is_null()) {
        auto rotationName = rotationJson->get().string_ref();
        if (!rotationName)
            return std::unexpected(std::move(rotationName.error()));
        auto rotation = rotationGroups_.get(rotationName->get());
        if (!rotation)
            return std::unexpected(std::move(rotation.error()));
        auto const& value = rotation->get();
        auto center = value.rotationCenter;
        if (auto centerJson = part.properties.find_ref("rotationCenter");
            centerJson && !centerJson->get().is_null()) {
            auto configuredCenter = json_decode<Vec2F>(centerJson->get());
            if (!configuredCenter)
                return std::unexpected(std::move(configuredCenter.error()));
            center = *configuredCenter;
        }
        float angle =
            sample && !sample->get().presentation_.get().portraitFlip
                ? angle_lerp(sample->get().interpolation(), value.previousAngle, value.currentAngle)
                : value.currentAngle;
        transformation = Mat3F::rotation(angle, center) * transformation;
    }
    if (auto anchorJson = part.properties.find_ref("anchorPart")) {
        auto anchorName = anchorJson->get().string_ref();
        if (!anchorName)
            return std::unexpected(std::move(anchorName.error()));
        // A stack-local link is unwound automatically on both success and failure.
        AnchorPath current{partName, path};
        auto anchor = query_part_transformation_(anchorName->get(), sample, std::cref(current));
        if (!anchor)
            return std::unexpected(std::move(anchor.error()));
        transformation = *anchor * transformation;
    }
    if (cache) {
        cache->get().transform = transformation;
        cache->get().poseGeneration = sample->get().presentation_.get().poseGeneration;
    }
    return transformation;
}

std::expected<Mat3F, StarException>
NetworkedAnimator::query_final_part_transformation_(String const& partName,
                                                    SampleView sample) const {
    auto part = query_part_transformation_(partName, sample, std::nullopt);
    if (!part)
        return std::unexpected(std::move(part.error()));
    return global_transformation() * *part;
}

std::expected<std::optional<Vec2F>, StarException>
NetworkedAnimator::query_part_point_(String const& partName, String const& propertyName,
                                     SampleView sample) const {
    auto active =
        sample ? animatedParts_.active_part(partName, sample->get().presentation_.get().parts)
               : animatedParts_.active_part(partName);
    if (!active)
        return std::unexpected(std::move(active.error()));
    auto property = active->get().properties.value(propertyName);
    if (!property)
        return std::optional<Vec2F>{};
    auto value = property.as<Vec2F>();
    if (!value)
        return std::unexpected(std::move(value.error()));
    auto transform = query_final_part_transformation_(partName, sample);
    if (!transform)
        return std::unexpected(std::move(transform.error()));
    return std::optional<Vec2F>(transform->transform_point(*value));
}

std::expected<std::optional<PolyF>, StarException>
NetworkedAnimator::query_part_poly_(String const& partName, String const& propertyName,
                                    SampleView sample) const {
    auto active =
        sample ? animatedParts_.active_part(partName, sample->get().presentation_.get().parts)
               : animatedParts_.active_part(partName);
    if (!active)
        return std::unexpected(std::move(active.error()));
    auto property = active->get().properties.value(propertyName);
    if (!property)
        return std::optional<PolyF>{};
    auto value = property.as<PolyF>();
    if (!value)
        return std::unexpected(std::move(value.error()));
    auto transform = query_final_part_transformation_(partName, sample);
    if (!transform)
        return std::unexpected(std::move(transform.error()));
    value->transform(*transform);
    return std::optional<PolyF>(std::move(*value));
}

void NetworkedAnimator::set_net_tag_(NetTags& tags, String name, std::optional<String> value) {
    if (!value) {
        tags.remove(name);
        return;
    }
    auto const& script = ImageScriptScope::current();
    if (auto existing = tags.find_ref(name); existing && existing->get().value == *value) {
        // A new producer of the same bytes is not a network change.
        existing->get().script = script;
        return;
    }
    tags.push(std::move(name), {std::move(*value), script});
}

void NetworkedAnimator::set_global_tag(String tagName, std::optional<String> tagValue) {
    set_net_tag_(globalTags_, std::move(tagName), std::move(tagValue));
}

void NetworkedAnimator::remove_global_tag(String const& tagName) {
    globalTags_.remove(tagName);
}

std::optional<std::reference_wrapper<String const>>
NetworkedAnimator::global_tag(String const& tagName) const {
    return globalTags_.find_ref(tagName).transform(
        [](auto tag) { return std::cref(tag.get().value); });
}

void NetworkedAnimator::set_part_tag(String const& partType, String tagName,
                                     std::optional<String> tagValue) {
    set_net_tag_(partTags_[partType], std::move(tagName), std::move(tagValue));
}

void NetworkedAnimator::set_local_tag(String tagName, std::optional<String> tagValue,
                                      AssetRenderPartPtr source) {
    if (tagValue)
        localTags_.set(std::move(tagName),
                       {std::move(*tagValue), std::move(source), ImageScriptScope::current()});
    else
        localTags_.remove(tagName);
}

void NetworkedAnimator::set_part_drawables(String const& partName, List<Drawable> drawables) {
    partDrawables_.set(partName, std::move(drawables));
}
void NetworkedAnimator::add_part_drawables(String const& partName, List<Drawable> drawables) {
    partDrawables_[partName].append_range(drawables);
}
std::expected<NetworkedAnimator::AnimationTags, StarException>
NetworkedAnimator::animation_tags_(SampleView sample) const {
    auto tags = localTags_;
    if (sample) {
        for (auto const& [name, tag] : sample->get().presentation_.get().tags) {
            if (!tag.active)
                continue;
            if (tag.value)
                tags.set(name, {*tag.value, tag.source, tag.script});
            else
                tags.remove(name);
        }
    }
    if (version() > 0) {
        tags.set("relativePath", {relativePath_, {}, {}});
        auto parts = sample.transform(
            [](auto view) { return std::ref(view.get().presentation_.get().parts); });
        for (auto const& [name, type] : animatedParts_.stateTypes_) {
            auto active = animatedParts_.resolve_state_(type, parts);
            if (!active)
                return std::unexpected(std::move(active.error()));
            auto const& state = active->get();
            tags.set(name + "_frame",
                     {static_cast<String>(Star::to_string(state.frame + 1)), {}, {}});
            tags.set(name + "_frameIndex",
                     {static_cast<String>(Star::to_string(state.frame)), {}, {}});
            tags.set(name + "_state", {state.stateName, {}, {}});
            if (auto property = state.properties.find_ref("animationTags")) {
                auto authored = property->get().iterate_object();
                if (!authored)
                    return std::unexpected(std::move(authored.error()));
                for (auto const& [tag, entry] : *authored) {
                    if (!tags.contains(tag)) {
                        auto value = entry.as<String>();
                        if (!value)
                            return std::unexpected(std::move(value.error()));
                        tags.set(tag, {std::move(*value), {}, {}});
                    }
                }
            }
        }
    }
    return tags;
}

class NetworkedAnimator::PartTagContext {
public:
    PartTagContext(AnimationTags const& animation, NetTags const& part, NetTags const& global,
                   std::optional<unsigned> frame)
        : animation_(animation),
          part_(part),
          global_(global),
          frame_(frame) {}

    StringView lookup(StringView tag, AssetRenderPartPtr& source, ImageScriptSource& script) const {
        auto expand = [&](auto const& entry) {
            if (entry.script && !entry.value.empty() &&
                (!script || entry.value.utf8().contains('?')))
                script = entry.script;
            return StringView(entry.value);
        };
        if (auto value = animation_.get().find_ref(tag)) {
            if (!source && value->get().source && !value->get().value.empty())
                source = value->get().source;
            return expand(value->get());
        }
        if (auto value = part_.get().find_ref(tag))
            return expand(value->get());
        if (auto value = global_.get().find_ref(tag))
            return expand(value->get());
        return StringView("default");
    }

    StringView lookup_image(StringView tag, AssetRenderPartPtr& source, ImageScriptSource& script) {
        if (tag == "frame")
            return frame_tag_(frameText_, 1);
        if (tag == "frameIndex")
            return frame_tag_(frameIndexText_, 0);
        return lookup(tag, source, script);
    }
private:
    StringView frame_tag_(std::optional<String>& text, unsigned offset) const {
        if (!frame_)
            return StringView("default");
        if (!text)
            text.emplace(static_cast<String>(Star::to_string(*frame_ + offset)));
        return StringView(*text);
    }

    std::reference_wrapper<AnimationTags const> animation_;
    std::reference_wrapper<NetTags const> part_;
    std::reference_wrapper<NetTags const> global_;
    std::optional<unsigned> frame_;
    std::optional<String> frameText_;
    std::optional<String> frameIndexText_;
};

std::expected<String, StarException>
NetworkedAnimator::query_apply_part_tags_(String const& partName, String apply,
                                          SampleView sample) const {
    auto active =
        sample ? animatedParts_.active_part(partName, sample->get().presentation_.get().parts)
               : animatedParts_.active_part(partName);
    if (!active)
        return std::unexpected(std::move(active.error()));
    auto partTags = partTags_.get(partName);
    if (!partTags)
        return std::unexpected(std::move(partTags.error()));
    auto tags = animation_tags_(sample);
    if (!tags)
        return std::unexpected(std::move(tags.error()));
    auto const& state = active->get().activeState;
    PartTagContext context(*tags, partTags->get(), globalTags_,
                           state ? std::optional<unsigned>{state->frame} : std::nullopt);
    AssetRenderPartPtr source;
    ImageScriptSource script;
    auto applied = apply.maybe_lookup_tags_view(
        [&](StringView tag) { return context.lookup_image(tag, source, script); });
    return applied ? std::move(*applied) : std::move(apply);
}

void NetworkedAnimator::set_processing_directives(Directives const& directives) {
    processingDirectives_.update([&](Directives& current) {
        bool changed = current != directives;
        if (changed || current.script_source() != directives.script_source())
            current = directives;
        return changed;
    });
}

void NetworkedAnimator::set_zoom(float zoom) {
    zoom_.set(zoom);
}

bool NetworkedAnimator::flipped() const {
    return flipped_.get();
}

float NetworkedAnimator::flipped_relative_center_line() const {
    return flippedRelativeCenterLine_.get();
}

void NetworkedAnimator::set_flipped(bool flipped, float relativeCenterLine) {
    flipped_.set(flipped);
    flippedRelativeCenterLine_.set(relativeCenterLine);
}

void NetworkedAnimator::set_animation_rate(float rate) {
    animationRate_.set(rate);
}

float NetworkedAnimator::animation_rate() {
    return animationRate_.get();
}

bool NetworkedAnimator::has_rotation_group(String const& rotationGroup) const {
    return rotationGroups_.contains(rotationGroup);
}

std::expected<void, StarException>
NetworkedAnimator::rotate_group(String const& rotationGroup, float targetAngle, bool immediate) {
    auto groupResult = rotationGroups_.get(rotationGroup);
    if (!groupResult)
        return std::unexpected(std::move(groupResult.error()));
    auto& group = groupResult->get();
    group.targetAngle.set(targetAngle);

    if (immediate) {
        group.currentAngle = targetAngle;
        group.previousAngle = targetAngle;
        group.netImmediateEvent.trigger();
    }
    return {};
}

std::expected<float, StarException>
NetworkedAnimator::query_current_rotation_angle_(String const& rotationGroup,
                                                 SampleView sample) const {
    auto entry = rotationGroups_.get(rotationGroup);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    auto const& group = entry->get();
    return sample
               ? angle_lerp(sample->get().interpolation(), group.previousAngle, group.currentAngle)
               : group.currentAngle;
}

bool NetworkedAnimator::has_transformation_group(String const& transformationGroup) const {
    return transformationGroups_.contains(transformationGroup);
}

std::expected<void, StarException>
NetworkedAnimator::translate_transformation_group(String const& transformationGroup,
                                                  Vec2F const& translation) {
    auto groupResult = transformationGroups_.get(transformationGroup);
    if (!groupResult)
        return std::unexpected(std::move(groupResult.error()));
    auto& group = groupResult->get();
    group.set_affine_transform(Mat3F::translation(translation) * group.affine_transform());
    return {};
}

std::expected<void, StarException>
NetworkedAnimator::rotate_transformation_group(String const& transformationGroup, float rotation,
                                               Vec2F const& rotationCenter) {
    auto groupResult = transformationGroups_.get(transformationGroup);
    if (!groupResult)
        return std::unexpected(std::move(groupResult.error()));
    auto& group = groupResult->get();
    group.set_affine_transform(Mat3F::rotation(rotation, rotationCenter) *
                               group.affine_transform());
    return {};
}

std::expected<void, StarException>
NetworkedAnimator::scale_transformation_group(String const& transformationGroup, float scale,
                                              Vec2F const& scaleCenter) {
    auto groupResult = transformationGroups_.get(transformationGroup);
    if (!groupResult)
        return std::unexpected(std::move(groupResult.error()));
    auto& group = groupResult->get();
    group.set_affine_transform(Mat3F::scaling(scale, scaleCenter) * group.affine_transform());
    return {};
}

std::expected<void, StarException>
NetworkedAnimator::scale_transformation_group(String const& transformationGroup, Vec2F const& scale,
                                              Vec2F const& scaleCenter) {
    auto groupResult = transformationGroups_.get(transformationGroup);
    if (!groupResult)
        return std::unexpected(std::move(groupResult.error()));
    auto& group = groupResult->get();
    group.set_affine_transform(Mat3F::scaling(scale, scaleCenter) * group.affine_transform());
    return {};
}

std::expected<void, StarException>
NetworkedAnimator::transform_transformation_group(String const& transformationGroup, float a,
                                                  float b, float c, float d, float tx, float ty) {
    auto groupResult = transformationGroups_.get(transformationGroup);
    if (!groupResult)
        return std::unexpected(std::move(groupResult.error()));
    auto& group = groupResult->get();
    Mat3F transform = Mat3F(a, b, tx, c, d, ty, 0, 0, 1);
    group.set_affine_transform(transform * group.affine_transform());
    return {};
}

std::expected<void, StarException>
NetworkedAnimator::reset_transformation_group(String const& transformationGroup) {
    auto entry = transformationGroups_.get(transformationGroup);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    entry->get().set_affine_transform(Mat3F::identity());
    return {};
}

std::expected<void, StarException>
NetworkedAnimator::set_transformation_group(String const& transformationGroup, Mat3F transform) {
    auto entry = transformationGroups_.get(transformationGroup);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    entry->get().set_affine_transform(transform);
    return {};
}

std::expected<Mat3F, StarException>
NetworkedAnimator::get_transformation_group(String const& transformationGroup) {
    auto entry = transformationGroups_.get(transformationGroup);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    return entry->get().affine_transform();
}
std::expected<void, StarException>
NetworkedAnimator::translate_local_transformation_group(String const& transformationGroup,
                                                        Vec2F const& translation) {
    auto groupResult = transformationGroups_.get(transformationGroup);
    if (!groupResult)
        return std::unexpected(std::move(groupResult.error()));
    auto& group = groupResult->get();
    group.set_local_affine_transform(Mat3F::translation(translation) *
                                     group.local_affine_transform());
    return {};
}

std::expected<void, StarException>
NetworkedAnimator::rotate_local_transformation_group(String const& transformationGroup,
                                                     float rotation, Vec2F const& rotationCenter) {
    auto groupResult = transformationGroups_.get(transformationGroup);
    if (!groupResult)
        return std::unexpected(std::move(groupResult.error()));
    auto& group = groupResult->get();
    group.set_local_affine_transform(Mat3F::rotation(rotation, rotationCenter) *
                                     group.local_affine_transform());
    return {};
}

std::expected<void, StarException>
NetworkedAnimator::scale_local_transformation_group(String const& transformationGroup, float scale,
                                                    Vec2F const& scaleCenter) {
    auto groupResult = transformationGroups_.get(transformationGroup);
    if (!groupResult)
        return std::unexpected(std::move(groupResult.error()));
    auto& group = groupResult->get();
    group.set_local_affine_transform(Mat3F::scaling(scale, scaleCenter) *
                                     group.local_affine_transform());
    return {};
}

std::expected<void, StarException>
NetworkedAnimator::scale_local_transformation_group(String const& transformationGroup,
                                                    Vec2F const& scale, Vec2F const& scaleCenter) {
    auto groupResult = transformationGroups_.get(transformationGroup);
    if (!groupResult)
        return std::unexpected(std::move(groupResult.error()));
    auto& group = groupResult->get();
    group.set_local_affine_transform(Mat3F::scaling(scale, scaleCenter) *
                                     group.local_affine_transform());
    return {};
}

std::expected<void, StarException> NetworkedAnimator::transform_local_transformation_group(
    String const& transformationGroup, float a, float b, float c, float d, float tx, float ty) {
    auto groupResult = transformationGroups_.get(transformationGroup);
    if (!groupResult)
        return std::unexpected(std::move(groupResult.error()));
    auto& group = groupResult->get();
    Mat3F transform = Mat3F(a, b, tx, c, d, ty, 0, 0, 1);
    group.set_local_affine_transform(transform * group.local_affine_transform());
    return {};
}

std::expected<void, StarException>
NetworkedAnimator::reset_local_transformation_group(String const& transformationGroup) {
    auto entry = transformationGroups_.get(transformationGroup);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    entry->get().set_local_affine_transform(Mat3F::identity());
    return {};
}

std::expected<void, StarException>
NetworkedAnimator::set_local_transformation_group(String const& transformationGroup,
                                                  Mat3F transform) {
    auto entry = transformationGroups_.get(transformationGroup);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    entry->get().set_local_affine_transform(transform);
    return {};
}

std::expected<Mat3F, StarException>
NetworkedAnimator::get_local_transformation_group(String const& transformationGroup) {
    auto entry = transformationGroups_.get(transformationGroup);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    return entry->get().local_affine_transform();
}

bool NetworkedAnimator::has_particle_emitter(String const& emitterName) const {
    return particleEmitters_.contains(emitterName);
}

std::expected<void, StarException>
NetworkedAnimator::set_particle_emitter_active(String const& emitterName, bool active) {
    auto entry = particleEmitters_.get(emitterName);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    entry->get().active.set(active);
    return {};
}

std::expected<void, StarException>
NetworkedAnimator::set_particle_emitter_emission_rate(String const& emitterName,
                                                      float emissionRate) {
    auto entry = particleEmitters_.get(emitterName);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    entry->get().emissionRate.set(emissionRate);
    return {};
}

std::expected<void, StarException>
NetworkedAnimator::set_particle_emitter_offset_region(String const& emitterName,
                                                      RectF const& offsetRegion) {
    auto entry = particleEmitters_.get(emitterName);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    entry->get().offsetRegion.set(offsetRegion);
    return {};
}

std::expected<void, StarException>
NetworkedAnimator::set_particle_emitter_burst_count(String const& emitterName,
                                                    unsigned burstCount) {
    auto entry = particleEmitters_.get(emitterName);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    entry->get().burstCount.set(burstCount);
    return {};
}

std::expected<void, StarException>
NetworkedAnimator::burst_particle_emitter(String const& emitterName) {
    auto entry = particleEmitters_.get(emitterName);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    entry->get().burstEvent.trigger();
    return {};
}

bool NetworkedAnimator::has_light(String const& lightName) const {
    return lights_.contains(lightName);
}

std::expected<void, StarException> NetworkedAnimator::set_light_active(String const& lightName,
                                                                       bool active) {
    auto entry = lights_.get(lightName);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    entry->get().active.set(active);
    return {};
}

std::expected<void, StarException> NetworkedAnimator::set_light_position(String const& lightName,
                                                                         Vec2F position) {
    auto lightResult = lights_.get(lightName);
    if (!lightResult)
        return std::unexpected(std::move(lightResult.error()));
    auto& light = lightResult->get();
    light.xPosition.set(position[0]);
    light.yPosition.set(position[1]);
    return {};
}

std::expected<void, StarException> NetworkedAnimator::set_light_color(String const& lightName,
                                                                      Color color) {
    auto entry = lights_.get(lightName);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    entry->get().color.set(color);
    return {};
}

std::expected<void, StarException> NetworkedAnimator::set_light_point_angle(String const& lightName,
                                                                            float angle) {
    auto entry = lights_.get(lightName);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    entry->get().pointAngle.set(angle * constants::DEGREES_TO_RADIANS);
    return {};
}

bool NetworkedAnimator::has_sound(String const& soundName) const {
    return sounds_.contains(soundName);
}

std::expected<void, StarException> NetworkedAnimator::set_sound_pool(String const& soundName,
                                                                     StringList soundPool) {
    auto entry = sounds_.get(soundName);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    entry->get().soundPool.set(std::move(soundPool));
    return {};
}

std::expected<void, StarException> NetworkedAnimator::set_sound_position(String const& soundName,
                                                                         Vec2F const& position) {
    auto soundResult = sounds_.get(soundName);
    if (!soundResult)
        return std::unexpected(std::move(soundResult.error()));
    auto& sound = soundResult->get();
    sound.xPosition.set(position[0]);
    sound.yPosition.set(position[1]);
    return {};
}

std::expected<void, StarException>
NetworkedAnimator::set_sound_volume(String const& soundName, float volume, float rampTime) {
    auto soundResult = sounds_.get(soundName);
    if (!soundResult)
        return std::unexpected(std::move(soundResult.error()));
    auto& sound = soundResult->get();
    sound.volumeTarget.set(volume);
    sound.volumeRampTime.set(rampTime);
    return {};
}

std::expected<void, StarException>
NetworkedAnimator::set_sound_pitch_multiplier(String const& soundName, float pitchMultiplier,
                                              float rampTime) {
    auto soundResult = sounds_.get(soundName);
    if (!soundResult)
        return std::unexpected(std::move(soundResult.error()));
    auto& sound = soundResult->get();
    sound.pitchMultiplierTarget.set(pitchMultiplier);
    sound.pitchMultiplierRampTime.set(rampTime);
    return {};
}

std::expected<void, StarException> NetworkedAnimator::play_sound(String const& soundName,
                                                                 int loops) {
    auto soundResult = sounds_.get(soundName);
    if (!soundResult)
        return std::unexpected(std::move(soundResult.error()));
    auto& sound = soundResult->get();
    sound.loops.set(loops);
    sound.signals.send(SoundSignal::Play);
    return {};
}

std::expected<void, StarException> NetworkedAnimator::stop_all_sounds(String const& soundName,
                                                                      float rampTime) {
    auto soundResult = sounds_.get(soundName);
    if (!soundResult)
        return std::unexpected(std::move(soundResult.error()));
    auto& sound = soundResult->get();
    sound.volumeRampTime.set(rampTime);
    sound.signals.send(SoundSignal::StopAll);
    return {};
}

std::expected<void, StarException> NetworkedAnimator::set_effect_enabled(String const& effect,
                                                                         bool enabled) {
    auto entry = effects_.get(effect);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    entry->get().enabled.set(enabled);
    return {};
}

std::expected<List<Drawable>, StarException>
NetworkedAnimator::query_drawables_(Vec2F const& position, SampleView sample) const {
    List<Drawable> drawables;
    if (auto result = collect_drawables_(drawables, position, sample); !result)
        return std::unexpected(std::move(result.error()));
    return drawables;
}

std::expected<List<std::pair<Drawable, float>>, StarException>
NetworkedAnimator::query_drawables_with_z_level_(Vec2F const& position, SampleView sample) const {
    List<std::pair<Drawable, float>> drawables;
    if (auto result = collect_drawables_(drawables, position, sample); !result)
        return std::unexpected(std::move(result.error()));
    return drawables;
}

std::expected<void, StarException> NetworkedAnimator::Sample::append_layered_drawables(
    LayeredDrawables& layers, Vec2F const& translate, bool includeBack) const {
    auto firstFront = layers.front.size();
    auto firstBack = layers.back.size();
    auto result = animator_.collect_drawables_(layers.front, translate, std::cref(*this),
                                               includeBack ? std::optional(std::ref(layers.back))
                                                           : std::nullopt);
    if (!result) {
        layers.front.resize(firstFront);
        layers.back.resize(firstBack);
    }
    return result;
}

namespace {
std::expected<float, StarException> image_z(JsonObject const& properties, bool flipped) {
    if (flipped) {
        auto z = properties.value("flippedZLevel").opt<float>();
        if (!z)
            return std::unexpected(std::move(z.error()));
        if (*z)
            return **z;
    }
    return properties.value("zLevel").opt<float>().transform(
        [](auto z) { return z.value_or(0.f); });
}

std::expected<std::optional<std::reference_wrapper<String const>>, StarException>
image_template(JsonObject const& properties, bool flipped) {
    auto alternate = flipped ? properties.find_ref("flippedImage") : std::nullopt;
    if (alternate && !alternate->get().is_null())
        return alternate->get().string_ref();
    auto image = properties.find_ref("image");
    if (!image || !image->get().is_type(Json::Type::String))
        return std::nullopt;
    return image->get().string_ref();
}

}  // namespace

std::expected<std::span<NetworkedAnimator::ImageLayer>, StarException>
NetworkedAnimator::image_layers_(String const& part, Json const& source, bool flipped) const {
    auto object = source.object_ref();
    if (!object)
        return std::unexpected(std::move(object.error()));
    if (object->get().empty())
        return std::span<ImageLayer>{};
    if (!imageLayers_)
        imageLayers_ = std::make_unique<StableStringMap<ImageLayers>>();
    auto& cache = (*imageLayers_)[part];
    if (cache.source.get() == std::addressof(object->get()) && cache.flipped == flipped)
        return cache.ordered;

    // A frame/state may replace imageParts. Publish only a complete list; tags,
    // inherited defaults and group poses are evaluated at draw time.
    auto owner = source.object_ptr();
    if (!owner)
        return std::unexpected(std::move(owner.error()));
    ImageLayers next{std::move(*owner), flipped, {}};
    next.ordered.reserve(next.source->size());
    for (auto const& [name, value] : *next.source) {
        if (value.is_null())
            continue;
        auto properties = value.object_ref();
        if (!properties)
            return std::unexpected(std::move(properties.error()));
        auto const& props = properties->get();
        auto image = image_template(props, flipped);
        if (!image)
            return std::unexpected(std::move(image.error()));
        if (!*image || (**image).get().empty())
            continue;
        auto z = image_z(props, flipped);
        if (!z)
            return std::unexpected(std::move(z.error()));
        auto centered = props.value("centered").opt<bool>();
        if (!centered)
            return std::unexpected(std::move(centered.error()));
        auto fullbright = props.value("fullbright").opt<bool>();
        if (!fullbright)
            return std::unexpected(std::move(fullbright.error()));
        auto& layer = next.ordered.emplace_back(std::cref(name), *properties, **image, *z,
                                                *centered, *fullbright);
        if (auto groups = props.find_ref("transformationGroups")) {
            if (auto read = read_groups(groups->get(), layer.groups); !read)
                return std::unexpected(std::move(read.error()));
        }
    }
    std::sort(next.ordered.begin(), next.ordered.end(),
              [](ImageLayer const& a, ImageLayer const& b) {
                  return a.z == b.z ? a.name.get() < b.name.get() : a.z < b.z;
              });
    cache = std::move(next);
    return cache.ordered;
}

template <typename Output>
requires(std::same_as<Output, Drawable> || std::same_as<Output, std::pair<Drawable, float>>)
std::expected<void, StarException> NetworkedAnimator::collect_drawables_(
    List<Output>& drawables, Vec2F const& position, SampleView sample,
    std::optional<std::reference_wrapper<List<Drawable>>> back) const {
    std::size_t const partCount = animatedParts_.const_parts().size();
    if (!partCount)
        return {};

    // A draw may itself run inside a Lua callback. Authored literals and the
    // shared sprite cache must not capture that caller or a previous tag writer.
    ImageScriptScope drawing(ImageScriptSource{});
    SmallList<std::reference_wrapper<Directives const>, 4> effectDirectives;
    for (auto const& [name, effect] : effects_) {
        if (!effect.enabled.get())
            continue;
        if (effect.type == "flash") {
            if (!(effect.timer > effect.time / 2))
                continue;
        } else if (effect.type != "directive") {
            return std::unexpected(NetworkedAnimatorException(
                Star::format("No such NetworkedAnimator effect type '{}'", effect.type)));
        }
        if (!effect.directives.empty())
            effectDirectives.push_back(std::cref(effect.directives));
    }
    auto tags = animation_tags_(sample);
    if (!tags)
        return std::unexpected(std::move(tags.error()));

    struct Part {
        std::reference_wrapper<AnimatedPartSet::ActivePartInformation const> active;
        std::reference_wrapper<String const> name;
        std::span<Drawable const> attachments;
        float z;
        std::span<ImageLayer> layers;
    };
    SmallList<Part, 16> parts;
    parts.reserve(partCount);
    std::size_t drawableCount = partCount;
    auto const portraitFlip =
        sample ? sample->get().presentation_.get().portraitFlip : std::nullopt;
    bool const flipped = portraitFlip.value_or(flipped_.get());
    bool const hasAnimationTags = version() > 0;
    auto attachmentsFor = [&](String const& name) -> std::span<Drawable const> {
        if (sample) {
            auto override = sample->get().presentation_.get().drawables.find_ref(name);
            if (override && override->get().active) {
                auto const& drawables = override->get().drawables;
                return drawables ? std::span<Drawable const>(drawables->get())
                                 : std::span<Drawable const>{};
            }
        }
        if (auto attached = partDrawables_.find_ref(name))
            return attached->get();
        return {};
    };
    auto collectPart = [&](String const& name, AnimatedPartSet::ActivePartInformation const& active)
        -> std::expected<void, StarException> {
        auto z = image_z(active.properties, flipped);
        if (!z)
            return std::unexpected(std::move(z.error()));
        auto attachments = attachmentsFor(name);
        drawableCount += attachments.size();
        std::span<ImageLayer> layers;
        if (hasAnimationTags) {
            auto source = active.properties.find_ref("imageParts");
            if (source && !source->get().is_null()) {
                auto resolved = image_layers_(name, source->get(), flipped);
                if (!resolved)
                    return std::unexpected(resolved.error().with_context(
                        Star::format("Reading imageParts: Part '{}'", name)));
                layers = *resolved;
                drawableCount += layers.size();
            }
        }
        parts.push_back({std::cref(active), std::cref(name), attachments, *z, layers});
        return {};
    };
    auto collected =
        sample ? animatedParts_.for_each_active_part(collectPart,
                                                     sample->get().presentation_.get().parts)
               : animatedParts_.for_each_active_part(collectPart);
    if (!collected)
        return std::unexpected(std::move(collected.error()));
    std::sort(parts.begin(), parts.end(), [](Part const& a, Part const& b) { return a.z < b.z; });

    auto emit = [&](Drawable drawable, Mat3F const& transform, float z) {
        drawable.transform(transform);
        if constexpr (std::same_as<Output, Drawable>) {
            if (back) {
                // Both signed zeros go in front and NaNs in neither layer, even under fast-math.
                static_assert(std::numeric_limits<float>::is_iec559);
                constexpr auto SIGN = std::uint32_t{1} << 31;
                constexpr auto INFINITY_BITS =
                    std::bit_cast<std::uint32_t>(std::numeric_limits<float>::infinity());
                auto bits = std::bit_cast<std::uint32_t>(z);
                auto magnitude = bits & ~SIGN;
                if (magnitude > INFINITY_BITS)
                    return;
                if ((bits & SIGN) && magnitude != 0) {
                    back->get().push_back(std::move(drawable));
                    return;
                }
            }
        }
        if (drawables.empty())
            drawables.reserve(drawableCount);
        if constexpr (std::same_as<Output, Drawable>)
            drawables.push_back(std::move(drawable));
        else
            drawables.emplace_back(std::move(drawable), z);
    };
    std::shared_ptr<ImageMetadataDatabase const> metadata;
    auto ensureMetadata = [&]() -> std::expected<void, StarException> {
        if (!metadata) {
            auto loaded = root_.get().content().get<ImageMetadataDatabase>();
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            metadata = std::move(*loaded);
        }
        return {};
    };
    Mat3F const globalTransform =
        global_transformation_(flipped, portraitFlip ? 0.f : flippedRelativeCenterLine_.get());
    for (auto const& entry : parts) {
        auto const& active = entry.active.get();
        auto const& name = entry.name.get();
        auto image = image_template(active.properties, hasAnimationTags && flipped);
        if (!image)
            return std::unexpected(std::move(image.error()));
        auto centeredValue = active.properties.value("centered").template opt<bool>();
        if (!centeredValue)
            return std::unexpected(std::move(centeredValue.error()));
        auto fullbright = active.properties.value("fullbright").template opt<bool>();
        if (!fullbright)
            return std::unexpected(std::move(fullbright.error()));
        bool const partCentered = centeredValue->value_or(true);
        bool const partFullbright = fullbright->value_or(false);

        auto partTags = partTags_.get(name);
        if (!partTags)
            return std::unexpected(std::move(partTags.error()));
        auto const& state = active.activeState;
        PartTagContext context(*tags, partTags->get(), globalTags_,
                               state ? std::optional<unsigned>{state->frame} : std::nullopt);
        auto processing = [&](JsonObject const& properties, AssetRenderPartPtr& source)
            -> std::expected<Directives, StarException> {
            auto property = properties.find_ref("processingDirectives");
            if (!property || property->get().is_null())
                return Directives{};
            auto text = property->get().string_ref();
            if (!text)
                return std::unexpected(std::move(text.error()));
            if (text->get().empty())
                return Directives{};
            if (hasAnimationTags) {
                ImageScriptSource script;
                auto applied = text->get().maybe_lookup_tags_view(
                    [&](StringView tag) { return context.lookup(tag, source, script); });
                if (applied) {
                    ImageScriptScope scope(std::move(script));
                    return Directives(std::move(*applied));
                }
            }
            return Directives(text->get());
        };
        AssetRenderPartPtr directiveSource;
        auto partDirectives = processing(active.properties, directiveSource);
        if (!partDirectives)
            return std::unexpected(std::move(partDirectives.error()));
        auto stateDirectives = state ? processing(state->properties, directiveSource)
                                     : std::expected<Directives, StarException>{};
        if (!stateDirectives)
            return std::unexpected(std::move(stateDirectives.error()));

        auto partTransform = query_part_transformation_(name, sample, std::nullopt);
        if (!partTransform)
            return std::unexpected(std::move(partTransform.error()));
        auto transform = globalTransform * *partTransform;
        transform.translate(position);

        auto drawImage = [&](String const& text,
                             std::optional<std::reference_wrapper<ImageLayer>> layer)
            -> std::expected<void, StarException> {
            // An attachment (notably a held item) already has a more specific consumer.
            auto renderPart = AssetRenderScope::current().part;
            AssetRenderPartPtr source;
            ImageScriptSource script;
            auto processed = text.maybe_lookup_tags_view(
                [&](StringView tag) { return context.lookup_image(tag, source, script); });
            String const& usedImage = processed ? *processed : text;
            if (usedImage.empty())
                return {};
            auto initial = usedImage.at(0);
            if (!initial)
                return std::unexpected(std::move(initial.error()));
            if (*initial == ':' || *initial == '?')
                return {};
            // Prefer the supplier of the sprite to one providing only directives.
            if (!source)
                source = directiveSource;
            std::optional<Directives> extra;
            if (layer) {
                auto directives = processing(layer->get().properties, source);
                if (!directives)
                    return std::unexpected(std::move(directives.error()));
                extra.emplace(std::move(*directives));
            }
            bool centered = layer ? layer->get().centered.value_or(partCentered) : partCentered;
            auto& cached = layer ? layer->get().cached : cachedPartDrawables_[name];
            if (!renderPart || renderPart->slot.empty()) {
                auto slot = source ? std::string_view(source->slot) : std::string_view{};
                auto item = source ? std::string_view(source->item) : std::string_view{};
                if (!cached.renderPart || cached.renderPart->slot != slot ||
                    cached.renderPart->item != item) {
                    if (layer) {
                        auto label = std::format("{}.imageParts.{}", name.utf8(),
                                                 layer->get().name.get().utf8());
                        cached.renderPart = asset_render_part(label, slot, item);
                    } else {
                        cached.renderPart = asset_render_part(name.utf8(), slot, item);
                    }
                }
                renderPart = cached.renderPart;
            }
            if (cached.path != usedImage || cached.centered != centered) {
                auto loaded = ensureMetadata();
                if (!loaded)
                    return std::unexpected(std::move(loaded.error()));
                // A tagged mask can be disabled independently of the base
                // sprite. Keep the unmodified expansion as the cache key.
                String resolved;
                auto path = std::cref(usedImage);
                if (processed) {
                    auto const& bytes = usedImage.utf8();
                    auto mask = bytes.rfind("?addmask=:");
                    if (mask != std::string::npos &&
                        bytes.find('?', mask + 1) == std::string::npos &&
                        text.utf8().contains("?addmask=<")) {
                        resolved = String(std::string_view(bytes).substr(0, mask));
                        path = std::cref(resolved);
                    }
                }
                if (*initial != '/') {
                    resolved = AssetPath::relative_to(relativePath_, path.get());
                    path = std::cref(resolved);
                }
                AssetPath image(path.get());
                image.script = script;
                image.referrer = animationOrigin_;
                image.render.part = renderPart;
                auto created = Drawable::make_image(*metadata, std::move(image), 1.0f / TILE_PIXELS,
                                                    centered, Vec2F());
                if (!created)
                    return std::unexpected(std::move(created.error()));
                created->image_part().image.render = {};
                created->image_part().image.script.reset();
                cached.path = processed ? std::move(*processed) : String(usedImage);
                cached.centered = centered;
                cached.drawable = std::move(*created);
            }

            Drawable drawable = cached.drawable;
            auto& imagePart = drawable.image_part();
            imagePart.image.script = std::move(script);
            imagePart.image.render.part = std::move(renderPart);
            AssetRenderScope::capture(imagePart.image.render);
            auto append = [&](Directives const& directives) -> std::expected<void, StarException> {
                if (directives.empty())
                    return {};
                if (!centered) {
                    imagePart.image.directives += directives;
                    return {};
                }
                auto loaded = ensureMetadata();
                if (!loaded)
                    return std::unexpected(std::move(loaded.error()));
                auto added = imagePart.add_directives(*metadata, directives, true);
                if (!added)
                    return std::unexpected(std::move(added.error()));
                return {};
            };
            auto addedBase = append(processingDirectives_.get());
            if (!addedBase)
                return std::unexpected(std::move(addedBase.error()));
            for (Directives const& directives : effectDirectives) {
                auto added = append(directives);
                if (!added)
                    return std::unexpected(std::move(added.error()));
            }
            auto addedPart = append(*partDirectives);
            if (!addedPart)
                return std::unexpected(std::move(addedPart.error()));
            auto addedState = append(*stateDirectives);
            if (!addedState)
                return std::unexpected(std::move(addedState.error()));
            drawable.fullbright =
                layer ? layer->get().fullbright.value_or(partFullbright) : partFullbright;
            if (layer) {
                if (auto added = append(*extra); !added)
                    return added;
                if (!layer->get().groups.empty()) {
                    auto groups = query_group_transformation_(layer->get().groups, sample);
                    if (!groups)
                        return std::unexpected(std::move(groups.error()));
                    emit(std::move(drawable), transform * *groups, entry.z);
                    return {};
                }
            }
            emit(std::move(drawable), transform, entry.z);
            return {};
        };
        if (*image) {
            if (auto drawn = drawImage((**image).get(), {}); !drawn)
                return std::unexpected(std::move(drawn.error()));
        }
        // Image Z is part-local. The whole stack follows its parent's Z,
        // including the scripted attachments drawn last.
        for (auto& layer : entry.layers) {
            if (auto drawn = drawImage(layer.image, std::ref(layer)); !drawn)
                return std::unexpected(drawn.error().with_context(
                    Star::format("Drawing imageParts: Part '{}', layer '{}'", name, layer.name.get())));
        }
        for (auto const& attached : entry.attachments)
            emit(attached, transform, entry.z);
    }
    return {};
}

template <typename Prepare>
std::expected<bool, StarException>
NetworkedAnimator::prepare_transform_(TransformCircuit& fault, SampleView sample,
                                      std::string_view operation, Prepare&& prepare) const {
    auto& logger = root_.get().logger();
    // The anchor chain can change on either endpoint of an interpolated frame,
    // including through a sample-local override. Continuous motion changes the
    // matrix, not the properties decoded to build it. Never memoize mutable parts.
    auto pose = [&](bool capture) {
        if (animatedParts_.mutablePartsExposed_)
            return false;
        if (capture) {
            fault.sampled = sample.has_value();
            fault.frames.clear();
            fault.frames.reserve(animatedParts_.stateTypes_.size());
        } else if (fault.sampled != sample.has_value() ||
                   fault.frames.size() != animatedParts_.stateTypes_.size()) {
            return false;
        }
        auto parts = sample.transform([](auto view) {
            return std::ref(view.get().presentation_.get().parts);
        });
        std::size_t i = 0;
        for (auto const& [name, type] : animatedParts_.stateTypes_) {
            auto active = animatedParts_.resolve_state_(type, parts);
            if (!active)
                return false; // Unknown input: run the actual query rather than skip it.
            auto const& state = parts ? parts->get().states[type.presentationIndex].propertyState
                                      : type.activeStateReference;
            auto const& cursor = active->get();
            if (capture) {
                fault.frames.push_back({state, cursor.frame, cursor.nextFrame});
            } else {
                auto const& frame = fault.frames[i++];
                if (frame.state != state || frame.current != cursor.frame ||
                    frame.next != cursor.nextFrame)
                    return false;
            }
        }
        return true;
    };
    if (fault.circuit.blocked(logger)) {
        if (pose(false))
            return false;
        fault.circuit.success();
    }
    auto prepared = prepare();
    if (prepared) {
        fault.circuit.success();
        return true;
    }
    auto& error = prepared.error();
    if (animatedParts_.mutablePartsExposed_) {
        if (auto result = recover_event_error<NetworkedAnimatorException>(logger, operation,
                                                                          std::move(error)); !result)
            return std::unexpected(std::move(result.error()));
        return false;
    }
    if (!recoverable_content_error<MapException, NetworkedAnimatorException>(error))
        return std::unexpected(std::move(error));
    if (auto logged = fault.circuit.failure(logger, operation, error); !logged)
        return std::unexpected(logged.error().with_related(error, "Rejected animation transform"));
    if (fault.circuit.blocked(logger) && !pose(true))
        fault.circuit.success();
    return false;
}

std::expected<void, StarException>
NetworkedAnimator::append_light_sources_(List<LightSource>& lights, Vec2F const& translate,
                                         SampleView sample) const {
    if (lights_.empty())
        return {};
    auto initialSize = lights.size();
    auto rollback = [&](StarException&& error) {
        lights.resize(initialSize);
        return std::unexpected(std::move(error));
    };
    std::optional<Mat3F> global;
    bool const flipped = flipped_.get();
    for (auto const& [name, light] : lights_) {
        if (!light.active.get())
            continue;

        Vec2F position = {light.xPosition.get(), light.yPosition.get()};
        float pointAngle = normalize_angle(light.pointAngle.get());
        auto transform = [&]() -> std::expected<void, StarException> {
            Mat3F transformation = Mat3F::identity();
            if (light.anchorPart) {
                auto anchor = query_part_transformation_(*light.anchorPart, sample, std::nullopt);
                if (!anchor)
                    return std::unexpected(std::move(anchor.error()));
                transformation = *anchor;
            }
            auto group = query_group_transformation_(light.transformationGroups, sample);
            if (!group)
                return std::unexpected(std::move(group.error()));
            transformation = *group * transformation;
            position = transformation.transform_point(position);
            pointAngle = transformation.transform_angle(pointAngle);
            if (light.rotationGroup) {
                auto rotation = rotationGroups_.get(*light.rotationGroup);
                if (!rotation)
                    return std::unexpected(std::move(rotation.error()));
                auto const& rg = rotation->get();
                float angle = sample ? angle_lerp(sample->get().interpolation(), rg.previousAngle,
                                                  rg.currentAngle)
                                     : rg.currentAngle;
                Vec2F center = light.rotationCenter.value_or(rg.rotationCenter);
                position = (position - center).rotate(angle) + center;
                pointAngle += angle;
            }
            return {};
        };
        auto prepared = prepare_transform_(light.transformFault, sample,
                                           "Transforming animator light", transform);
        if (!prepared)
            return rollback(std::move(prepared.error()));
        if (!*prepared)
            continue;
        if (!global)
            global.emplace(global_transformation());
        position = global->transform_point(position);
        if (flipped) {
            if (pointAngle > 0)
                pointAngle =
                    std::numbers::pi / 2 + normalize_angle(std::numbers::pi / 2 - pointAngle);
            else
                pointAngle =
                    -std::numbers::pi / 2 - normalize_angle(pointAngle + std::numbers::pi / 2);
        }

        Color color = light.color.get();
        if (light.flicker)
            color.set_value(
                std::clamp(color.value() * light.flicker->value(SinWeightOperator<float>()), 0.0f,
                           1.0f));

        lights.push_back(LightSource{position + translate, color.to_rgb_f(),
                                     light.pointLight ? LightType::Point : LightType::Spread,
                                     light.pointBeam, pointAngle, light.beamAmbience});
    }
    return {};
}

std::expected<std::shared_ptr<AudioInstance>, StarException>
NetworkedAnimator::load_sound_(String const& path) const {
    auto assets = root_.get().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    AssetReferenceScope reference(animationOrigin_);
    auto voice = (*assets)->audio(path).and_then(
        [](auto const& audio) { return AudioInstance::create(*audio); });
    if (!voice) {
        if (auto result = recover_event_error(root_.get().logger(), "Loading animator sound",
                                               std::move(voice.error())); !result)
            return std::unexpected(std::move(result.error()));
        return {};
    }
    return voice;
}

std::expected<void, StarException> NetworkedAnimator::update_state_sounds_(
    DynamicTarget& target, String const& name,
    AnimatedPartSet::ActiveStateInformation const& state) const {
    // Sample even unchanged pools to preserve the RNG stream, but only decode and load
    // a new identity. A rejected event is consumed just like a successful play.
    using Playback = DynamicTarget::PersistentSound;
    auto prepare = [&](Json const& sound, bool changed, bool loop)
        -> std::expected<Playback, StarException> {
        std::reference_wrapper<Json const> selected = sound;
        if (sound.is_type(Json::Type::Array)) {
            auto pool = sound.array_ref();
            if (!pool)
                return std::unexpected(std::move(pool.error()));
            if (pool->get().empty())
                return {};
            auto pick = root_.get().random().sample_ref(pool->get());
            if (!pick)
                return std::unexpected(std::move(pick.error()));
            selected = *pick;
        } else if (!sound.is_type(Json::Type::String)) {
            return {};
        }
        if (!changed)
            return {};

        auto rejected = [&](StarException error) -> std::expected<Playback, StarException> {
            if (auto result = recover_event_error(root_.get().logger(),
                                                   "Reading animator state sound", std::move(error));
                !result)
                return std::unexpected(std::move(result.error()));
            return Playback{{sound, state.stateName}, {}};
        };
        auto file = selected.get().string_ref();
        if (!file)
            return rejected(std::move(file.error()));
        if (file->get().empty())
            return {};
        std::string_view rangeKey = loop ? "persistentSoundRangeMultiplier"
                                         : "immediateSoundRangeMultiplier";
        auto range = state.properties.value(rangeKey, 1.f).as<float>();
        if (!range)
            return rejected(std::move(range.error()));
        float stopTime = 0;
        if (loop) {
            auto ramp = state.properties.value("persistentSoundStopTime", 0.f).as<float>();
            if (!ramp)
                return rejected(std::move(ramp.error()));
            stopTime = *ramp;
        }
        auto voice = load_sound_(AssetPath::relative_to(relativePath_, file->get()));
        if (!voice)
            return std::unexpected(std::move(voice.error()));
        if (!*voice)
            return Playback{{sound, state.stateName}, {}};
        (*voice)->set_range_multiplier(*range);
        (*voice)->set_position(global_transformation().transform_point(Vec2F{}));
        if (loop) {
            (*voice)->set_loops(-1);
            target.pendingAudios_.push_back(*voice);
        } else {
            target.pendingAudios_.push_back(std::move(*voice));
        }
        return Playback{{sound, {}}, std::move(*voice), stopTime};
    };

    auto persistent = state.properties.find_ref("persistentSound");
    auto active = target.statePersistentSounds_.find_ref(name);
    if (persistent || active) {
        bool changed = !active || !persistent ||
                       !active->get().identity.matches(persistent->get(), state.stateName) ||
                       (active->get().audio && active->get().audio->finished());
        auto next = persistent ? prepare(persistent->get(), changed, true)
                               : std::expected<Playback, StarException>{};
        if (!next)
            return std::unexpected(std::move(next.error()));
        if (changed) {
            if (active && active->get().audio)
                active->get().audio->stop(active->get().stopRampTime);
            if (!next->identity.sound.is_null())
                target.statePersistentSounds_[name] = std::move(*next);
            else if (active)
                target.statePersistentSounds_.remove(name);
        }
    }

    auto immediate = state.properties.find_ref("immediateSound");
    if (!immediate) {
        target.stateImmediateSounds_.remove(name);
        return {};
    }
    auto last = target.stateImmediateSounds_.find_ref(name);
    bool play = !last || !last->get().matches(immediate->get(), state.stateName);
    auto once = prepare(immediate->get(), play, false);
    if (!once)
        return std::unexpected(std::move(once.error()));
    if (play)
        target.stateImmediateSounds_[name] = {immediate->get(),
                                               std::move(once->identity.rejectedState)};
    return {};
}

std::expected<void, StarException>
NetworkedAnimator::update_independent_sounds_(DynamicTarget& target) {
    for (auto& [name, entry] : sounds_) {
        auto& activeSounds = target.independentSounds_;
        std::optional<Vec2F> position;
        auto basePosition = [&]() -> Vec2F const& {
            if (!position)
                position = global_transformation().transform_point(
                    Vec2F(entry.xPosition.get(), entry.yPosition.get()));
            return *position;
        };
        auto updateLevels = [&](AudioInstance& audio) {
            audio.set_volume(entry.volumeTarget.get(), entry.volumeRampTime.get());
            audio.set_pitch_multiplier(entry.pitchMultiplierTarget.get(),
                                       entry.pitchMultiplierRampTime.get());
        };
        auto deliver = [&](List<SoundSignal> const& signals,
                           std::size_t& nextSignal) -> std::expected<void, StarException> {
            for (; nextSignal < signals.size(); ++nextSignal) {
                if (signals[nextSignal] == SoundSignal::StopAll) {
                    if (auto active = activeSounds.find_ref(name)) {
                        for (auto const& audio : active->get())
                            audio->stop(entry.volumeRampTime.get());
                        activeSounds.remove(name);
                    }
                    continue;
                }
                if (signals[nextSignal] != SoundSignal::Play)
                    continue;
                auto const& pool = entry.soundPool.get();
                if (pool.empty())
                    continue;
                auto selected = root_.get().random().sample_ref(pool);
                if (!selected)
                    return std::unexpected(std::move(selected.error()));
                if (!selected->get().empty()) {
                    auto audio = load_sound_(selected->get());
                    if (!audio)
                        return std::unexpected(std::move(audio.error()));
                    if (!*audio)
                        continue;
                    (*audio)->set_range_multiplier(entry.rangeMultiplier);
                    (*audio)->set_loops(entry.loops.get());
                    (*audio)->set_position(basePosition());
                    updateLevels(**audio);
                    activeSounds[name].push_back(*audio);
                    target.pendingAudios_.push_back(std::move(*audio));
                }
            }
            return {};
        };

        // receive() acknowledges the whole batch. Retain its uncommitted suffix
        // across an infrastructure failure and deliver it before reading newer signals.
        if (!entry.retrySignals.empty()) {
            auto delivered = deliver(entry.retrySignals, entry.nextRetrySignal);
            if (!delivered)
                return delivered;
            entry.retrySignals = {};
        }
        auto signals = entry.signals.receive();
        std::size_t nextSignal = 0;
        if (auto delivered = deliver(signals, nextSignal); !delivered) {
            entry.retrySignals = std::move(signals);
            entry.nextRetrySignal = nextSignal;
            return delivered;
        }

        if (auto active = activeSounds.find_ref(name)) {
            for (auto const& audio : active->get()) {
                if (auto base = target.currentAudioBasePositions_.find_ref(audio))
                    base->get() = basePosition();
                updateLevels(*audio);
            }
        }
    }
    return {};
}

namespace {
// Portraits must validate the same state switches as update(), but never
// publish them to logical lights or particle emitters.
template <typename Lights, typename Emitters>
std::expected<void, StarException> apply_state_switches(JsonObject const& properties,
                                                        Lights& lights, Emitters& emitters) {
    auto apply = [&](std::string_view property, auto& targets,
                     bool active) -> std::expected<void, StarException> {
        auto names = properties.find_ref(property);
        if (!names)
            return {};
        auto entries = names->get().iterate_array();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        for (auto const& nameJson : *entries) {
            auto name = nameJson.as<String>();
            if (!name)
                return std::unexpected(std::move(name.error()));
            auto entry = targets.get(*name);
            if (!entry)
                return std::unexpected(std::move(entry.error()));
            if constexpr (!std::is_const_v<std::remove_reference_t<decltype(targets)>>)
                entry->get().active.set(active);
        }
        return {};
    };
    if (auto result = apply("lightsOn", lights, true); !result)
        return result;
    if (auto result = apply("lightsOff", lights, false); !result)
        return result;
    if (auto result = apply("particleEmittersOn", emitters, true); !result)
        return result;
    return apply("particleEmittersOff", emitters, false);
}
}  // namespace

bool NetworkedAnimator::requires_portrait_clone_() const {
    // A zero tick can snap rotations or restart flash timers. A retained
    // parts() reference can also add parts that need clone-time tag binding.
    return animatedParts_.mutablePartsExposed_ || !rotationGroups_.empty() || !effects_.empty() ||
           !is_finite(animationRate_.get());
}

void NetworkedAnimator::stage_portrait_(Sample& staged) const {
    // As with a logical reset, defer property resolution until after the
    // overrides. update(0) invalidates parts, using their current affine pose
    // as the base of the next evaluation, not the prior interpolation endpoint.
    auto& parts = staged.presentation_.get().parts;
    parts.logicalReset = true;
    for (auto const& [name, type] : animatedParts_.stateTypes_) {
        auto& cache = parts.states[type.presentationIndex];
        cache.state.stateTypeName = name;
        cache.state.stateName = type.activeState.stateName;
        cache.state.reverse = type.activeState.reverse;
        cache.state.timer = type.activeState.timer;
        cache.initialized = true;
    }
}

std::expected<void, StarException> NetworkedAnimator::update_portrait_(Sample& staged) const {
    auto& presentation = staged.presentation_.get();
    // Positive cycles already have bounded timers. A negative-duration
    // transition still validates its target even though dt == 0 cannot advance it.
    for (auto const& [name, type] : animatedParts_.stateTypes_) {
        auto& cache = presentation.parts.states[type.presentationIndex];
        auto const& state = cache.overrideState ? *cache.overrideState : *type.activeStateReference;
        if (state.cycle <= 0) {
            if (state.animationMode == AnimatedPartSet::Transition &&
                cache.state.timer > state.cycle) {
                auto next = type.states.get(state.transitionState);
                if (!next)
                    return std::unexpected(std::move(next.error()));
            }
            cache.state.timer = 0;
        }
    }
    auto checked = animatedParts_.for_each_active_state(
        [&](String const&, AnimatedPartSet::ActiveStateInformation const& state) {
            return apply_state_switches(state.properties, lights_, particleEmitters_);
        },
        presentation.parts);
    if (!checked)
        return checked;
    if (version() > 0) {
        for (auto const& [name, group] : transformationGroups_) {
            auto transform =
                animation_group_transformation_(name, group, group.animation_affine_transform(),
                                                std::cref(staged));
            if (!transform)
                return std::unexpected(std::move(transform.error()));
            // Match the decomposition and recomposition performed by the logical group.
            AnimatedPartSet::AffinePose pose;
            pose.set_animation_affine_transform(*transform);
            auto& cache = presentation.groups[group.presentationIndex];
            cache.animationTransform = pose.animation_affine_transform();
            cache.stateGeneration = presentation.stateGeneration;
        }
    }
    return {};
}

std::expected<List<Drawable>, StarException> NetworkedAnimator::draw_portrait_(Sample& staged,
                                                                               bool flipped) const {
    auto& presentation = staged.presentation_.get();
    presentation.portraitFlip = flipped;
    presentation.invalidate_part_transforms();
    return staged.drawables({});
}

std::expected<List<Drawable>, StarException>
NetworkedAnimator::portrait_drawables(bool flipped) const {
    if (animatedParts_.mutablePartsExposed_) {
        auto clone = create(*this);
        if (!clone)
            return std::unexpected(std::move(clone.error()));
        (*clone)->set_flipped(flipped, 0.0f);
        return (*clone)->drawables({});
    }
    auto staged = sample(1.f);
    return draw_portrait_(staged, flipped);
}

std::expected<void, StarException>
NetworkedAnimator::update(float dt,
                          std::optional<std::reference_wrapper<DynamicTarget>> dynamicTarget) {
    dt *= animationRate_.get();

    auto animated = animatedParts_.update(dt);
    if (!animated)
        return std::unexpected(std::move(animated.error()));

    auto statesUpdated = animatedParts_.for_each_active_state(
        [&](String const& stateType, AnimatedPartSet::ActiveStateInformation const& activeState)
            -> std::expected<void, StarException> {
            if (dynamicTarget) {
                if (auto sounds =
                        update_state_sounds_(dynamicTarget->get(), stateType, activeState);
                    !sounds)
                    return sounds;
            }

            return apply_state_switches(activeState.properties, lights_, particleEmitters_);
        });
    if (!statesUpdated)
        return statesUpdated;
    if (version() > 0) {
        for (auto& [name, group] : transformationGroups_) {
            group.animationBaseTransform = group.animation_affine_transform();
            auto transform =
                animation_group_transformation_(name, group, group.animationBaseTransform,
                                                std::nullopt);
            if (!transform)
                return std::unexpected(std::move(transform.error()));
            group.set_animation_affine_transform(*transform);
        }
    }

    for (auto& [name, rotation] : rotationGroups_) {
        rotation.previousAngle = rotation.currentAngle;
        if (rotation.angularVelocity == 0.0f)
            rotation.currentAngle = rotation.targetAngle.get();
        else
            rotation.currentAngle =
                approach_angle(rotation.targetAngle.get(), rotation.currentAngle,
                               rotation.angularVelocity * dt);
    }

    if (dynamicTarget) {
        auto& target = dynamicTarget->get();
        auto& random = root_.get().random();
        for (auto& [name, emitter] : particleEmitters_) {
            auto bursts = emitter.burstEvent.pull_occurrences();
            if (emitter.invalidConfig)
                continue;
            unsigned emissionCycles = 0;
            if (emitter.active.get()) {
                auto rate = emitter.emissionRate.get();
                emitter.timer =
                    std::min(emitter.timer, 1.0f / (rate + emitter.emissionRateVariance));
                if (emitter.timer <= 0.0f) {
                    ++emissionCycles;
                    auto variance = random.uniform_float(-emitter.emissionRateVariance,
                                                         emitter.emissionRateVariance);
                    if (!variance)
                        return std::unexpected(std::move(variance.error()));
                    emitter.timer = 1.0f / (rate + *variance);
                } else {
                    emitter.timer -= dt;
                }
            }

            auto count = emitter.burstCount.get();
            if (count != 0 &&
                bursts > (std::numeric_limits<unsigned>::max() - emissionCycles) / count)
                return std::unexpected(NetworkedAnimatorException(
                    Star::format("Particle emitter '{}' burst cycle count overflow", name)));
            emissionCycles += static_cast<unsigned>(bursts * count);
            if (emissionCycles == 0 || emitter.particleList.empty())
                continue;
            // Resolve the current pose only for due emissions. A broken frame consumes
            // its own bursts and timer cycle; a later frame may have a different anchor.
            Mat3F matrix = Mat3F::identity();
            auto transform = [&]() -> std::expected<void, StarException> {
                if (emitter.anchorPart) {
                    auto anchor = part_transformation(*emitter.anchorPart);
                    if (!anchor)
                        return std::unexpected(std::move(anchor.error()));
                    matrix = *anchor;
                }
                auto group = group_transformation(emitter.transformationGroups);
                if (!group)
                    return std::unexpected(std::move(group.error()));
                matrix = *group * matrix;
                if (emitter.rotationGroup) {
                    auto rotation = rotationGroups_.get(*emitter.rotationGroup);
                    if (!rotation)
                        return std::unexpected(std::move(rotation.error()));
                    auto const& rg = rotation->get();
                    Vec2F center = emitter.rotationCenter.value_or(rg.rotationCenter);
                    matrix = Mat3F::rotation(rg.currentAngle, center) * matrix;
                }
                return {};
            };
            auto prepared = prepare_transform_(emitter.transformFault, std::nullopt,
                                               "Transforming animator particle emitter", transform);
            if (!prepared)
                return std::unexpected(std::move(prepared.error()));
            if (!*prepared)
                continue;
            if (bursts && count)
                ++burstRevision_;

            auto transformation = global_transformation() * matrix;
            auto const& offsetRegion = emitter.offsetRegion.get();
            bool hasOffset = !offsetRegion.is_null();
            bool flipped = transformation.determinant() < 0;
            auto zoom = zoom_.get();
            auto emit = [&](ParticleEmitter::ParticleConfig const& config) {
                for (unsigned i = 0; i < config.count; ++i) {
                    Particle particle = config.creator();
                    particle.position += config.offset;
                    if (hasOffset) {
                        particle.position[0] +=
                            random.uniform_float() * offsetRegion.width() + offsetRegion.x_min();
                        particle.position[1] +=
                            random.uniform_float() * offsetRegion.height() + offsetRegion.y_min();
                    }

                    float speed = particle.velocity.magnitude();
                    particle.velocity = Vec2F::with_angle(transformation.transform_angle(
                                            particle.velocity.angle())) *
                                        speed;
                    particle.position = transformation.transform_point(particle.position);
                    particle.rotation = transformation.transform_angle(particle.rotation);
                    particle.size *= zoom;
                    if (config.flip != flipped)
                        particle.flip = !particle.flip;
                    if (flipped)
                        particle.rotation += std::numbers::pi;
                    target.pendingParticles_.push_back(std::move(particle));
                }
            };

            auto selectedCount = static_cast<unsigned>(emitter.randomSelectCount.get());
            if (selectedCount >= emitter.particleList.size()) {
                for (unsigned cycle = 0; cycle < emissionCycles; ++cycle) {
                    for (auto const& config : emitter.particleList)
                        emit(config);
                }
            } else {
                particleSelection_.resize(emitter.particleList.size());
                for (unsigned cycle = 0; cycle < emissionCycles; ++cycle) {
                    // A fresh authored order per cycle matches the old shuffled copy,
                    // including RNG consumption when selected_count is zero.
                    std::iota(particleSelection_.begin(), particleSelection_.end(), std::size_t{0});
                    random.shuffle(particleSelection_);
                    for (std::size_t i = 0; i < selectedCount; ++i)
                        emit(emitter.particleList[particleSelection_[i]]);
                }
            }
        }

        if (auto sounds = update_independent_sounds_(target); !sounds)
            return sounds;
    }

    for (auto& pair : lights_) {
        if (pair.second.flicker)
            pair.second.flicker->update(dt);
    }

    for (auto& pair : effects_) {
        if (pair.second.enabled.get()) {
            auto& effect = pair.second;
            if (effect.timer <= 0.0f)
                effect.timer = effect.time;
            else
                effect.timer -= dt;
        }
    }
    for (auto& [name, group] : transformationGroups_) {
        auto transform = group.affine_transform();
        group.previousTransform = group.presentationHistory ? group.currentTransform : transform;
        group.previousLocalTransform =
            group.presentationHistory ? group.currentLocalTransform : group.localTransform;
        group.currentLocalTransform = group.localTransform;
        group.currentTransform = transform;
        group.presentationHistory = true;
    }
    return {};
}

std::expected<void, StarException> NetworkedAnimator::finish_animations() {
    return animatedParts_.finish_animations();
}

void NetworkedAnimator::commit_local_reset_(Sample const& staged) {
    auto const& presentation = staged.presentation_.get();
    animatedParts_.commit_finished_states_(presentation.parts);
    for (auto& [name, group] : transformationGroups_) {
        if (auto const& local = presentation.groups[group.presentationIndex].localTransform)
            group.set_local_affine_transform(*local);
    }
    for (auto const& [name, tag] : presentation.tags) {
        if (tag.active) {
            ImageScriptScope scope(tag.script);
            set_local_tag(name, tag.value, tag.source);
        }
    }
}

Mat3F NetworkedAnimator::TransformationGroup::affine_transform() const {
    return Mat3F(xScale.get() * std::cos(xShear.get()), xScale.get() * std::sin(xShear.get()),
                 xTranslation.get(), yScale.get() * std::sin(yShear.get()),
                 yScale.get() * std::cos(yShear.get()), yTranslation.get(), 0, 0, 1);
}

void NetworkedAnimator::TransformationGroup::set_affine_transform(Mat3F const& matrix) {
    xTranslation.set(matrix[0][2]);
    yTranslation.set(matrix[1][2]);
    xScale.set(std::sqrt(square(matrix[0][0]) + square(matrix[0][1])));
    yScale.set(std::sqrt(square(matrix[1][0]) + square(matrix[1][1])));
    xShear.set(std::atan2(matrix[0][1], matrix[0][0]));
    yShear.set(std::atan2(matrix[1][0], matrix[1][1]));
}

void NetworkedAnimator::TransformationGroup::set_local_affine_transform(Mat3F const& matrix) {
    localTransform = matrix;
}

Mat3F NetworkedAnimator::TransformationGroup::local_affine_transform() const {
    return localTransform;
}

void NetworkedAnimator::TransformationGroup::set_animation_affine_transform(Mat3F const& matrix) {
    xTranslationAnimation = matrix[0][2];
    yTranslationAnimation = matrix[1][2];
    xScaleAnimation = std::sqrt(square(matrix[0][0]) + square(matrix[0][1]));
    yScaleAnimation = std::sqrt(square(matrix[1][0]) + square(matrix[1][1]));
    xShearAnimation = std::atan2(matrix[0][1], matrix[0][0]);
    yShearAnimation = std::atan2(matrix[1][0], matrix[1][1]);
}

Mat3F NetworkedAnimator::TransformationGroup::animation_affine_transform() const {
    return Mat3F(xScaleAnimation * std::cos(xShearAnimation),
                 xScaleAnimation * std::sin(xShearAnimation), xTranslationAnimation,
                 yScaleAnimation * std::sin(yShearAnimation),
                 yScaleAnimation * std::cos(yShearAnimation), yTranslationAnimation, 0, 0, 1);
}

std::expected<void, StarException> NetworkedAnimator::setup_net_states_() {
    clear_net_elements();

    if (auto registered = add_net_element(processingDirectives_); !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = add_net_element(zoom_); !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = add_net_element(flipped_); !registered)
        return std::unexpected(std::move(registered.error()));
    if (auto registered = add_net_element(flippedRelativeCenterLine_); !registered)
        return std::unexpected(std::move(registered.error()));

    if (auto registered = add_net_element(animationRate_); !registered)
        return std::unexpected(std::move(registered.error()));
    animationRate_.set_interpolator(lerp<float, float>);

    if (auto registered = add_net_element(globalTags_); !registered)
        return std::unexpected(std::move(registered.error()));

    auto partNames = animatedParts_.part_names();
    partNames.sort();
    for (auto const& part : partNames)
        if (auto registered = add_net_element(partTags_[part]); !registered)
            return std::unexpected(std::move(registered.error()));

    for (auto& pair : stateInfo_) {
        pair.second.reverse.set_compatibility_version(10);
        if (auto registered = add_net_element(pair.second.reverse); !registered)
            return std::unexpected(std::move(registered.error()));
        if (auto registered = add_net_element(pair.second.stateIndex); !registered)
            return std::unexpected(std::move(registered.error()));
        if (auto registered = add_net_element(pair.second.startedEvent); !registered)
            return std::unexpected(std::move(registered.error()));
    }

    for (auto& pair : transformationGroups_) {
        if (auto registered = add_net_element(pair.second.xTranslation); !registered)
            return std::unexpected(std::move(registered.error()));
        if (auto registered = add_net_element(pair.second.yTranslation); !registered)
            return std::unexpected(std::move(registered.error()));
        if (auto registered = add_net_element(pair.second.xScale); !registered)
            return std::unexpected(std::move(registered.error()));
        if (auto registered = add_net_element(pair.second.yScale); !registered)
            return std::unexpected(std::move(registered.error()));
        if (auto registered = add_net_element(pair.second.xShear); !registered)
            return std::unexpected(std::move(registered.error()));
        if (auto registered = add_net_element(pair.second.yShear); !registered)
            return std::unexpected(std::move(registered.error()));

        if (pair.second.interpolated) {
            pair.second.xTranslation.set_interpolator(lerp<float, float>);
            pair.second.yTranslation.set_interpolator(lerp<float, float>);
            pair.second.xScale.set_interpolator(lerp<float, float>);
            pair.second.yScale.set_interpolator(lerp<float, float>);
            pair.second.xShear.set_interpolator(angle_lerp<float, float>);
            pair.second.yShear.set_interpolator(angle_lerp<float, float>);
        }
    }

    for (auto& pair : rotationGroups_) {
        if (auto registered = add_net_element(pair.second.targetAngle); !registered)
            return std::unexpected(std::move(registered.error()));
        if (auto registered = add_net_element(pair.second.netImmediateEvent); !registered)
            return std::unexpected(std::move(registered.error()));
    }

    for (auto& pair : particleEmitters_) {
        if (auto registered = add_net_element(pair.second.emissionRate); !registered)
            return std::unexpected(std::move(registered.error()));
        if (auto registered = add_net_element(pair.second.burstCount); !registered)
            return std::unexpected(std::move(registered.error()));
        if (auto registered = add_net_element(pair.second.randomSelectCount); !registered)
            return std::unexpected(std::move(registered.error()));
        if (auto registered = add_net_element(pair.second.offsetRegion); !registered)
            return std::unexpected(std::move(registered.error()));
        if (auto registered = add_net_element(pair.second.active); !registered)
            return std::unexpected(std::move(registered.error()));
        if (auto registered = add_net_element(pair.second.burstEvent); !registered)
            return std::unexpected(std::move(registered.error()));

        pair.second.burstEvent.set_ignore_occurrences_on_net_load(true);
    }

    for (auto& pair : lights_) {
        if (auto registered = add_net_element(pair.second.active); !registered)
            return std::unexpected(std::move(registered.error()));
        if (auto registered = add_net_element(pair.second.xPosition); !registered)
            return std::unexpected(std::move(registered.error()));
        if (auto registered = add_net_element(pair.second.yPosition); !registered)
            return std::unexpected(std::move(registered.error()));
        if (auto registered = add_net_element(pair.second.color); !registered)
            return std::unexpected(std::move(registered.error()));
        if (auto registered = add_net_element(pair.second.pointAngle); !registered)
            return std::unexpected(std::move(registered.error()));

        pair.second.xPosition.set_fixed_point_base(0.0125f);
        pair.second.yPosition.set_fixed_point_base(0.0125f);
        pair.second.pointAngle.set_fixed_point_base(0.01f);

        pair.second.xPosition.set_interpolator(lerp<float, float>);
        pair.second.yPosition.set_interpolator(lerp<float, float>);
        pair.second.pointAngle.set_interpolator(angle_lerp<float, float>);
    }

    for (auto& pair : sounds_) {
        if (auto registered = add_net_element(pair.second.soundPool); !registered)
            return std::unexpected(std::move(registered.error()));
        if (auto registered = add_net_element(pair.second.xPosition); !registered)
            return std::unexpected(std::move(registered.error()));
        if (auto registered = add_net_element(pair.second.yPosition); !registered)
            return std::unexpected(std::move(registered.error()));
        if (auto registered = add_net_element(pair.second.volumeTarget); !registered)
            return std::unexpected(std::move(registered.error()));
        if (auto registered = add_net_element(pair.second.volumeRampTime); !registered)
            return std::unexpected(std::move(registered.error()));
        if (auto registered = add_net_element(pair.second.pitchMultiplierTarget); !registered)
            return std::unexpected(std::move(registered.error()));
        if (auto registered = add_net_element(pair.second.pitchMultiplierRampTime); !registered)
            return std::unexpected(std::move(registered.error()));
        if (auto registered = add_net_element(pair.second.loops); !registered)
            return std::unexpected(std::move(registered.error()));
        if (auto registered = add_net_element(pair.second.signals); !registered)
            return std::unexpected(std::move(registered.error()));
        pair.second.retrySignals = {};
        pair.second.nextRetrySignal = 0;

        pair.second.xPosition.set_fixed_point_base(0.0125f);
        pair.second.yPosition.set_fixed_point_base(0.0125f);

        pair.second.xPosition.set_interpolator(lerp<float, float>);
        pair.second.yPosition.set_interpolator(lerp<float, float>);
    }

    for (auto& pair : effects_)
        if (auto registered = add_net_element(pair.second.enabled); !registered)
            return std::unexpected(std::move(registered.error()));

    return {};
}

std::expected<void, StarException> NetworkedAnimator::net_elements_need_load(bool initial) {
    for (auto& pair : stateInfo_) {
        if (pair.second.startedEvent.pull_occurred() || initial) {
            auto changed =
                animatedParts_.set_active_state_index(pair.first, pair.second.stateIndex.get(),
                                                      true, pair.second.reverse.get());
            if (!changed)
                return std::unexpected(std::move(changed.error()));
        }
    }

    for (auto& pair : rotationGroups_) {
        if (pair.second.netImmediateEvent.pull_occurred() || initial) {
            pair.second.currentAngle = pair.second.targetAngle.get();
            pair.second.previousAngle = pair.second.currentAngle;
        }
    }
    return {};
}

std::expected<void, StarException> NetworkedAnimator::net_elements_need_store() {
    for (auto& pair : stateInfo_) {
        if (pair.second.wasUpdated || (version() < 1)) {
            pair.second.wasUpdated = false;
            auto index = animatedParts_.active_state_index(pair.first);
            if (!index)
                return std::unexpected(std::move(index.error()));
            pair.second.stateIndex.set(*index);
            auto reverse = animatedParts_.active_state_reverse(pair.first);
            if (!reverse)
                return std::unexpected(std::move(reverse.error()));
            pair.second.reverse.set(*reverse);
        }
    }
    return {};
}

std::uint8_t NetworkedAnimator::version() const {
    return animatorVersion_;
}

std::expected<Json, StarException>
NetworkedAnimator::merge_includes_(Root& root, Json const& config, Json const& includes,
                                   String const& relativePath, StringList& includeChain) {
    Json includedConfigs;
    auto paths = includes.iterate_array();
    if (!paths)
        return std::unexpected(std::move(paths.error()));
    for (auto const& path : *paths) {
        auto name = path.as<String>();
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto assets = root.assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto resolved = AssetPath::relative_to(relativePath, *name);
        if (std::ranges::find(includeChain, resolved) != includeChain.end())
            return std::unexpected(
                NetworkedAnimatorException::format("Animation include cycle: {} -> {}",
                                                   includeChain.join(" -> "), resolved));
        auto loaded = (*assets)->json(resolved);
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        auto nested = loaded->find("includes");
        if (!nested)
            return std::unexpected(std::move(nested.error()));
        if (*nested) {
            includeChain.push_back(std::move(resolved));
            auto merged =
                merge_includes_(root, *loaded, (*nested)->get(), relativePath, includeChain);
            includeChain.pop_back();
            if (!merged)
                return std::unexpected(std::move(merged.error()));
            *loaded = std::move(*merged);
        }
        includedConfigs = json_merge(includedConfigs, *loaded);
    }
    return json_merge(includedConfigs, config);
}

}  // namespace Star
