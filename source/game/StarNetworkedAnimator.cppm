module;
import std;
import star.format;
import star.json;
import star.random;
import star.periodic_function;
import star.ordered_map;
import star.matrix3;
import star.string;
import star.data_stream;
import star.poly;
import star.color;
import star.list;
import star.logging;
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

import star.animated_part_set;
import star.drawable;
import star.animation;
import star.particle;
import star.mixer;
import star.light_source;

import star.net_element_basic_fields;
import star.net_element_float_fields;
import star.net_element_containers;
import star.net_element_signal;
import star.net_element_sync_group;

namespace Star {

class Root;
struct AssetOrigin;

struct NetworkedAnimatorExceptionTag {
    static constexpr std::string_view name() {
        return "NetworkedAnimatorException";
    }
};
using NetworkedAnimatorException = StarError<NetworkedAnimatorExceptionTag, StarException>;

template <typename Pose, typename Sample>
concept animator_pose = requires(Pose& pose, Sample& staged) {
    { pose(staged) } -> std::same_as<std::expected<void, StarException>>;
};

// Wraps an AnimatedPartSet with a set of optional light sources and particle
// emitters to produce a network capable animation system.
class NetworkedAnimator : public NetElementSyncGroup {
    struct Presentation;
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    // Target for dynamic render data such as sounds and particles that are not
    // persistent and are instead produced during a call to update, and may need
    // to be tracked over time.
    class DynamicTarget {
    public:
        // Calls stop_audio().
        ~DynamicTarget();

        List<std::shared_ptr<AudioInstance>> pull_new_audios();
        List<Particle> pull_new_particles();

        // Stops all looping audio immediately and lets non-looping audio finish
        // normally
        void stop_audio();

        // Updates the base position of all un-pulled particles and all active
        // audio.  Not necessary to call, but if not called all pulled data will be
        // relative to (0, 0).
        void update_position(Vec2F const& position);
    private:
        friend class NetworkedAnimator;

        void clear_finished_audio_();

        struct StateSound {
            Json sound;
            // Another state may use the same file with valid playback properties.
            std::optional<String> rejectedState;

            bool matches(Json const& value, String const& state) const {
                return sound == value && (!rejectedState || *rejectedState == state);
            }
        };

        struct PersistentSound {
            StateSound identity;
            std::shared_ptr<AudioInstance> audio;
            float stopRampTime = 0;
        };

        Vec2F position_;
        bool positionedSinceAudioPull_ = false;
        List<std::shared_ptr<AudioInstance>> pendingAudios_;
        List<Particle> pendingParticles_;
        StringMap<PersistentSound> statePersistentSounds_;
        StringMap<StateSound> stateImmediateSounds_;
        StringMap<List<std::shared_ptr<AudioInstance>>> independentSounds_;
        HashMap<std::shared_ptr<AudioInstance>, Vec2F> currentAudioBasePositions_;
    };

    NetworkedAnimator(ConstructionKey, Root& root);
    [[nodiscard]] static std::expected<std::shared_ptr<NetworkedAnimator>, StarException>
    create(Root& root);
    // If passed a string as config, NetworkedAnimator will interpret this as a
    // config path, otherwise it is interpreted as the literal config.
    [[nodiscard]] static std::expected<std::shared_ptr<NetworkedAnimator>, StarException>
    create(Root& root, Json config, String relativePath = String());

    [[nodiscard]] static std::expected<std::shared_ptr<NetworkedAnimator>, StarException>
    create(NetworkedAnimator const& animator);
    NetworkedAnimator(NetworkedAnimator&&) = delete;
    NetworkedAnimator(NetworkedAnimator const&) = delete;
    NetworkedAnimator& operator=(NetworkedAnimator&&) = delete;
    NetworkedAnimator& operator=(NetworkedAnimator const&) = delete;

    struct LayeredDrawables {
        List<Drawable> back;
        List<Drawable> front;
    };

    // Borrows the animator and a reusable scratch slot; copies share the same slot.
    // The animator must outlive every sample. Use samples only within one logical
    // update/configuration interval; animator queries themselves remain logical.
    class Sample {
    public:
        Sample(NetworkedAnimator const& animator, float interpolation);
        Sample(Sample const& sample);
        ~Sample();
        Sample& operator=(Sample const&) = delete;
        float interpolation() const {
            return interpolation_;
        }
        [[nodiscard]] std::expected<String, StarException> state(String const& stateType) const;
        [[nodiscard]] std::expected<int, StarException> state_frame(String const& stateType) const;
        [[nodiscard]] std::expected<int, StarException>
        state_next_frame(String const& stateType) const;
        [[nodiscard]] std::expected<float, StarException>
        state_frame_progress(String const& stateType) const;
        [[nodiscard]] std::expected<float, StarException>
        state_timer(String const& stateType) const;
        [[nodiscard]] std::expected<bool, StarException>
        state_reverse(String const& stateType) const;
        [[nodiscard]] std::expected<float, StarException>
        state_cycle(String const& stateType, std::optional<String> state) const;
        [[nodiscard]] std::expected<int, StarException>
        state_frames(String const& stateType, std::optional<String> state) const;
        [[nodiscard]] std::expected<Json, StarException>
        state_property(String const& stateType, String const& propertyName,
                       std::optional<String> state = {}, std::optional<int> frame = {}) const;
        [[nodiscard]] std::expected<Json, StarException>
        state_next_property(String const& stateType, String const& propertyName) const;
        [[nodiscard]] std::expected<Json, StarException>
        part_property(String const& partName, String const& propertyName,
                      std::optional<String> stateType = {}, std::optional<String> state = {},
                      std::optional<int> frame = {}) const;
        [[nodiscard]] std::expected<Json, StarException>
        part_next_property(String const& partName, String const& propertyName) const;
        [[nodiscard]] std::expected<Mat3F, StarException>
        group_transformation(std::span<String const> groups) const;
        [[nodiscard]] std::expected<Mat3F, StarException>
        part_transformation(String const& partName) const;
        [[nodiscard]] std::expected<Mat3F, StarException>
        final_part_transformation(String const& partName) const;
        [[nodiscard]] std::expected<std::optional<Vec2F>, StarException>
        part_point(String const& partName, String const& propertyName) const;
        [[nodiscard]] std::expected<std::optional<PolyF>, StarException>
        part_poly(String const& partName, String const& propertyName) const;
        [[nodiscard]] std::expected<String, StarException> apply_part_tags(String const& partName,
                                                                           String apply) const;
        [[nodiscard]] std::expected<float, StarException>
        current_rotation_angle(String const& rotationGroup) const;
        [[nodiscard]] std::expected<List<Drawable>, StarException>
        drawables(Vec2F const& translate = Vec2F()) const;
        [[nodiscard]] std::expected<List<std::pair<Drawable, float>>, StarException>
        drawables_with_z_level(Vec2F const& translate = Vec2F()) const;
        // Split whole parts at Z=0, or append every part to the front for legacy effects.
        [[nodiscard]] std::expected<void, StarException>
        append_layered_drawables(LayeredDrawables& layers, Vec2F const& translate,
                                 bool includeBack) const;
        [[nodiscard]] std::expected<List<LightSource>, StarException>
        light_sources(Vec2F const& translate = Vec2F()) const;
        // Appends in animator order, leaving existing entries intact on query failure.
        [[nodiscard]] std::expected<void, StarException>
        append_light_sources(List<LightSource>& lights, Vec2F const& translate = Vec2F()) const;
        [[nodiscard]] std::expected<bool, StarException>
        has_state(String const& type, std::optional<String> const& state = {}) const;
        [[nodiscard]] std::expected<bool, StarException> set_local_state(String const& type,
                                                                         String const& state,
                                                                         bool startNew = false,
                                                                         bool reverse = false);
        void set_local_tag(String name, std::optional<String> value = {},
                           AssetRenderPartPtr source = {});
        // A provided list is borrowed until that override is replaced or the last sample copy dies.
        // No list explicitly suppresses the logical attachment for this part.
        void
        set_part_drawables(String const& name,
                           std::optional<std::reference_wrapper<List<Drawable> const>> drawables);
        [[nodiscard]] std::expected<void, StarException>
        reset_local_transformation_group(String const& name);
        [[nodiscard]] std::expected<void, StarException>
        rotate_local_transformation_group(String const& name, float rotation,
                                          Vec2F const& center = Vec2F());
        [[nodiscard]] std::expected<void, StarException>
        translate_local_transformation_group(String const& name, Vec2F const& translation);
        [[nodiscard]] std::expected<Mat3F, StarException>
        get_local_transformation_group(String const& name) const;
    private:
        friend class NetworkedAnimator;
        std::reference_wrapper<Presentation> presentation_;
        NetworkedAnimator const& animator_;
        float interpolation_;
    };
    [[nodiscard]] Sample sample(float interpolation) const;

    // Compare across completed updates, including replicated starts of the same state.
    std::uint64_t pose_revision() const {
        return animatedParts_.stateRevision_ + burstRevision_;
    }
    // Unposed portraits keep the current animation. Posed portraits apply the
    // local overrides first and evaluate one zero-duration update before drawing.
    [[nodiscard]] std::expected<List<Drawable>, StarException>
    portrait_drawables(bool flipped) const;
    template <animator_pose<Sample> Pose>
    requires animator_pose<Pose, NetworkedAnimator>
    [[nodiscard]] std::expected<List<Drawable>, StarException>
    portrait_drawables(bool flipped, Pose&& pose) const {
        if (requires_portrait_clone_()) {
            auto clone = create(*this);
            if (!clone)
                return std::unexpected(std::move(clone.error()));
            (*clone)->set_flipped(flipped);
            if (auto applied = pose(**clone); !applied)
                return std::unexpected(std::move(applied.error()));
            if (auto updated = (*clone)->update(0, {}); !updated)
                return std::unexpected(std::move(updated.error()));
            return (*clone)->drawables();
        }
        auto staged = sample(1.f);
        stage_portrait_(staged);
        if (auto applied = pose(staged); !applied)
            return std::unexpected(std::move(applied.error()));
        if (auto updated = update_portrait_(staged); !updated)
            return std::unexpected(std::move(updated.error()));
        return draw_portrait_(staged, flipped);
    }
    StringList state_types() const;
    [[nodiscard]] std::expected<StringList, StarException> states(String const& stateType) const;

    // Returns whether a state change occurred.  If start_new is true, always
    // forces a state change and starts the state off at the beginning even if
    // this state is already the current state.
    [[nodiscard]] std::expected<bool, StarException> set_state(String const& stateType,
                                                               String const& state,
                                                               bool startNew = false,
                                                               bool reverse = false);
    [[nodiscard]] std::expected<bool, StarException> set_local_state(String const& stateType,
                                                                     String const& state,
                                                                     bool startNew = false,
                                                                     bool reverse = false);
    [[nodiscard]] std::expected<void, StarException>
    validate_local_state(String const& type, String const& state) const;
    [[nodiscard]] std::expected<String, StarException> state(String const& stateType) const;
    [[nodiscard]] std::expected<int, StarException> state_frame(String const& stateType) const;
    [[nodiscard]] std::expected<int, StarException> state_next_frame(String const& stateType) const;
    [[nodiscard]] std::expected<float, StarException>
    state_frame_progress(String const& stateType) const;
    [[nodiscard]] std::expected<float, StarException> state_timer(String const& stateType) const;
    [[nodiscard]] std::expected<bool, StarException> state_reverse(String const& stateType) const;

    [[nodiscard]] std::expected<float, StarException>
    state_cycle(String const& stateType, std::optional<String> state) const;
    [[nodiscard]] std::expected<int, StarException> state_frames(String const& stateType,
                                                                 std::optional<String> state) const;

    [[nodiscard]] std::expected<bool, StarException>
    has_state(String const& stateType, std::optional<String> const& state = {}) const;

    StringMap<AnimatedPartSet::Part> const& const_parts() const;
    StringMap<AnimatedPartSet::Part>& parts();
    StringList part_names() const;

    // Queries, if it exists, a property value from the underlying
    // AnimatedPartSet for the given state or part.  If the property does not
    // exist, returns null.
    [[nodiscard]] std::expected<Json, StarException>
    state_property(String const& stateType, String const& propertyName,
                   std::optional<String> state = {}, std::optional<int> frame = {}) const;
    [[nodiscard]] std::expected<Json, StarException>
    state_next_property(String const& stateType, String const& propertyName) const;
    [[nodiscard]] std::expected<Json, StarException>
    part_property(String const& partName, String const& propertyName,
                  std::optional<String> stateType = {}, std::optional<String> state = {},
                  std::optional<int> frame = {}) const;
    [[nodiscard]] std::expected<Json, StarException>
    part_next_property(String const& partName, String const& propertyName) const;

    // Returns the transformation from flipping and zooming that is applied to
    // all parts in the NetworkedAnimator.
    Mat3F global_transformation() const;
    // The transformation applied from the given set of transformation groups
    [[nodiscard]] std::expected<Mat3F, StarException>
    group_transformation(std::span<String const> groups) const;
    // The transformation that is applied to the given part NOT including the
    // global transformation
    [[nodiscard]] std::expected<Mat3F, StarException>
    part_transformation(String const& partName) const;
    // Returns the total transformation for the given part, which includes the
    // global_transformation, as well as the part rotation, scaling, and
    // translation.
    [[nodiscard]] std::expected<Mat3F, StarException>
    final_part_transformation(String const& partName) const;

    // part_point / part_poly takes a property_name and looks up the associated part
    // property and interprets is a Vec2F or a PolyF, then applies the final part
    // transformation and returns it.
    [[nodiscard]] std::expected<std::optional<Vec2F>, StarException>
    part_point(String const& partName, String const& propertyName) const;
    [[nodiscard]] std::expected<std::optional<PolyF>, StarException>
    part_poly(String const& partName, String const& propertyName) const;

    // Every part image can have one or more <tag> directives in it, which if set
    // here will be replaced by the tag value when constructing Drawables.  All
    // Drawables can also have a <frame> tag which will be set to whatever the
    // current state frame is (1 indexed, so the first frame is 1).
    void set_global_tag(String tagName, std::optional<String> tagValue = {});
    void remove_global_tag(String const& tagName);
    std::optional<std::reference_wrapper<String const>> global_tag(String const& tagName) const;
    void set_part_tag(String const& partType, String tagName, std::optional<String> tagValue = {});
    void set_local_tag(String tagName, std::optional<String> tagValue = {},
                       AssetRenderPartPtr source = {});

    void set_part_drawables(String const& partName, List<Drawable> drawables);
    void add_part_drawables(String const& partName, List<Drawable> drawables);

    [[nodiscard]] std::expected<String, StarException> apply_part_tags(String const& partName,
                                                                       String apply) const;

    void set_processing_directives(Directives const& directives);
    void set_zoom(float zoom);
    bool flipped() const;
    float flipped_relative_center_line() const;
    void set_flipped(bool flipped, float relativeCenterLine = 0.0f);

    // Animation rate defaults to 1.0, which means normal animation speed.  This
    // can be used to globally speed up or slow down all components of
    // NetworkedAnimator together.
    void set_animation_rate(float rate);
    float animation_rate();

    // Given angle is an absolute angle.  Will rotate over time at the configured
    // angular velocity unless the immediate flag is set.
    bool has_rotation_group(String const& rotationGroup) const;
    [[nodiscard]] std::expected<void, StarException>
    rotate_group(String const& rotationGroup, float targetAngle, bool immediate = false);
    [[nodiscard]] std::expected<float, StarException>
    current_rotation_angle(String const& rotationGroup) const;

    // Transformation groups can be used for arbitrary part transforamtions.
    // They apply immediately, and are optionally interpolated on slaves.
    bool has_transformation_group(String const& transformationGroup) const;
    [[nodiscard]] std::expected<void, StarException>
    translate_transformation_group(String const& transformationGroup, Vec2F const& translation);
    [[nodiscard]] std::expected<void, StarException>
    rotate_transformation_group(String const& transformationGroup, float rotation,
                                Vec2F const& rotationCenter = Vec2F());
    [[nodiscard]] std::expected<void, StarException>
    scale_transformation_group(String const& transformationGroup, float scale,
                               Vec2F const& scaleCenter = Vec2F());
    [[nodiscard]] std::expected<void, StarException>
    scale_transformation_group(String const& transformationGroup, Vec2F const& scale,
                               Vec2F const& scaleCenter = Vec2F());
    [[nodiscard]] std::expected<void, StarException>
    transform_transformation_group(String const& transformationGroup, float a, float b, float c,
                                   float d, float tx, float ty);
    [[nodiscard]] std::expected<void, StarException>
    reset_transformation_group(String const& transformationGroup);
    [[nodiscard]] std::expected<void, StarException>
    set_transformation_group(String const& transformationGroup, Mat3F transform);
    [[nodiscard]] std::expected<Mat3F, StarException>
    get_transformation_group(String const& transformationGroup);

    [[nodiscard]] std::expected<void, StarException>
    translate_local_transformation_group(String const& transformationGroup,
                                         Vec2F const& translation);
    [[nodiscard]] std::expected<void, StarException>
    rotate_local_transformation_group(String const& transformationGroup, float rotation,
                                      Vec2F const& rotationCenter = Vec2F());
    [[nodiscard]] std::expected<void, StarException>
    scale_local_transformation_group(String const& transformationGroup, float scale,
                                     Vec2F const& scaleCenter = Vec2F());
    [[nodiscard]] std::expected<void, StarException>
    scale_local_transformation_group(String const& transformationGroup, Vec2F const& scale,
                                     Vec2F const& scaleCenter = Vec2F());
    [[nodiscard]] std::expected<void, StarException>
    transform_local_transformation_group(String const& transformationGroup, float a, float b,
                                         float c, float d, float tx, float ty);
    [[nodiscard]] std::expected<void, StarException>
    reset_local_transformation_group(String const& transformationGroup);
    [[nodiscard]] std::expected<void, StarException>
    set_local_transformation_group(String const& transformationGroup, Mat3F transform);
    [[nodiscard]] std::expected<Mat3F, StarException>
    get_local_transformation_group(String const& transformationGroup);

    bool has_particle_emitter(String const& emitterName) const;
    // Active particle emitters emit over time based on emission rate/variance.
    [[nodiscard]] std::expected<void, StarException>
    set_particle_emitter_active(String const& emitterName, bool active);
    // Set the emission rate in particles / sec for a given emitter
    [[nodiscard]] std::expected<void, StarException>
    set_particle_emitter_emission_rate(String const& emitterName, float emissionRate);
    // Set the optional particle emitter offset region, which particles will be
    // spread around randomly before being spawned
    [[nodiscard]] std::expected<void, StarException>
    set_particle_emitter_offset_region(String const& emitterName, RectF const& offsetRegion);

    // Number of times to cycle when emitting a burst of particles.
    [[nodiscard]] std::expected<void, StarException>
    set_particle_emitter_burst_count(String const& emitterName, unsigned burstCount);

    // Cause one time burst of all types of particles in an emitter looping around
    // burst_count times
    [[nodiscard]] std::expected<void, StarException>
    burst_particle_emitter(String const& emitterName);

    bool has_light(String const& lightName) const;
    [[nodiscard]] std::expected<void, StarException> set_light_active(String const& lightName,
                                                                      bool active);
    [[nodiscard]] std::expected<void, StarException> set_light_position(String const& lightName,
                                                                        Vec2F position);
    [[nodiscard]] std::expected<void, StarException> set_light_color(String const& lightName,
                                                                     Color color);
    [[nodiscard]] std::expected<void, StarException> set_light_point_angle(String const& lightName,
                                                                           float angle);

    bool has_sound(String const& soundName) const;
    [[nodiscard]] std::expected<void, StarException> set_sound_pool(String const& soundName,
                                                                    StringList soundPool);
    // Plays a sound from the given independent sound pool.  Multiple sounds may
    // be played as part of this group, and playing a new one will not interrupt
    // an older one.
    [[nodiscard]] std::expected<void, StarException> play_sound(String const& soundName,
                                                                int loops = 0);

    // Setting the sound position, volume, and speed will affect future sounds in
    // this group, as well as any still active sounds from this group.
    [[nodiscard]] std::expected<void, StarException> set_sound_position(String const& soundName,
                                                                        Vec2F const& position);

    [[nodiscard]] std::expected<void, StarException>
    set_sound_volume(String const& soundName, float volume, float rampTime = 0.0f);
    [[nodiscard]] std::expected<void, StarException>
    set_sound_pitch_multiplier(String const& soundName, float pitchMultiplier,
                               float rampTime = 0.0f);

    // Stop all sounds played from this sound group
    [[nodiscard]] std::expected<void, StarException> stop_all_sounds(String const& soundName,
                                                                     float rampTime = 0.0f);

    [[nodiscard]] std::expected<void, StarException> set_effect_enabled(String const& effect,
                                                                        bool enabled);

    [[nodiscard]] std::expected<List<Drawable>, StarException>
    drawables(Vec2F const& translate = Vec2F()) const;
    [[nodiscard]] std::expected<List<std::pair<Drawable, float>>, StarException>
    drawables_with_z_level(Vec2F const& translate = Vec2F()) const;

    [[nodiscard]] std::expected<List<LightSource>, StarException>
    light_sources(Vec2F const& translate = Vec2F()) const;
    // Appends in animator order, leaving existing entries intact on query failure.
    [[nodiscard]] std::expected<void, StarException>
    append_light_sources(List<LightSource>& lights, Vec2F const& translate = Vec2F()) const;

    // Dynamic target is optional, if not given, generated particles and sounds
    // will be discarded
    [[nodiscard]] std::expected<void, StarException>
    update(float dt, std::optional<std::reference_wrapper<DynamicTarget>> dynamicTarget);

    // Run through the current animations until the final frame, including any
    // transition animations.
    [[nodiscard]] std::expected<void, StarException> finish_animations();
    template <animator_pose<Sample> Pose>
    [[nodiscard]] std::expected<void, StarException> reset_local_animation(Pose&& pose) {
        auto staged = sample(1.f);
        if (auto finished = animatedParts_.stage_finished_states_(staged.presentation_.get().parts);
            !finished)
            return finished;
        if (auto applied = pose(staged); !applied)
            return applied;
        commit_local_reset_(staged);
        return {};
    }
    std::uint8_t version() const;
private:
    using SampleView = std::optional<std::reference_wrapper<Sample const>>;
    struct AnchorPath {
        String const& name;
        std::optional<std::reference_wrapper<AnchorPath const>> parent;
    };

    Presentation& acquire_presentation_() const;
    bool requires_portrait_clone_() const;
    void stage_portrait_(Sample& staged) const;
    [[nodiscard]] std::expected<void, StarException> update_portrait_(Sample& staged) const;
    [[nodiscard]] std::expected<List<Drawable>, StarException> draw_portrait_(Sample& staged,
                                                                              bool flipped) const;
    Mat3F global_transformation_(bool flipped, float center) const;
    void commit_local_reset_(Sample const& staged);
    [[nodiscard]] std::expected<String, StarException> query_state_(String const& stateType,
                                                                    SampleView sample) const;
    [[nodiscard]] std::expected<int, StarException> query_state_frame_(String const& stateType,
                                                                       SampleView sample) const;
    [[nodiscard]] std::expected<int, StarException>
    query_state_next_frame_(String const& stateType, SampleView sample) const;
    [[nodiscard]] std::expected<float, StarException>
    query_state_frame_progress_(String const& stateType, SampleView sample) const;
    [[nodiscard]] std::expected<float, StarException> query_state_timer_(String const& stateType,
                                                                         SampleView sample) const;
    [[nodiscard]] std::expected<bool, StarException> query_state_reverse_(String const& stateType,
                                                                          SampleView sample) const;
    [[nodiscard]] std::expected<float, StarException>
    query_state_cycle_(String const& stateType, std::optional<String> state,
                       SampleView sample) const;
    [[nodiscard]] std::expected<int, StarException> query_state_frames_(String const& stateType,
                                                                        std::optional<String> state,
                                                                        SampleView sample) const;
    [[nodiscard]] std::expected<Json, StarException>
    query_state_property_(String const& stateType, String const& propertyName,
                          std::optional<String> state, std::optional<int> frame,
                          SampleView sample) const;
    [[nodiscard]] std::expected<Json, StarException>
    query_state_next_property_(String const& stateType, String const& propertyName,
                               SampleView sample) const;
    [[nodiscard]] std::expected<Json, StarException>
    query_part_property_(String const& partName, String const& propertyName,
                         std::optional<String> stateType, std::optional<String> state,
                         std::optional<int> frame, SampleView sample) const;
    [[nodiscard]] std::expected<Json, StarException>
    query_part_next_property_(String const& partName, String const& propertyName,
                              SampleView sample) const;
    template <typename Groups>
    [[nodiscard]] std::expected<Mat3F, StarException>
    query_group_transformation_(Groups const& groups, SampleView sample) const;
    [[nodiscard]] std::expected<Mat3F, StarException>
    query_part_transformation_(String const& partName, SampleView sample,
                               std::optional<std::reference_wrapper<AnchorPath const>> path) const;
    [[nodiscard]] std::expected<Mat3F, StarException>
    query_final_part_transformation_(String const& partName, SampleView sample) const;
    [[nodiscard]] std::expected<std::optional<Vec2F>, StarException>
    query_part_point_(String const& partName, String const& propertyName, SampleView sample) const;
    [[nodiscard]] std::expected<std::optional<PolyF>, StarException>
    query_part_poly_(String const& partName, String const& propertyName, SampleView sample) const;
    struct AnimationTag {
        String value;
        AssetRenderPartPtr source;
        ImageScriptSource script;
    };
    using AnimationTags = HashMap<String, AnimationTag>;
    class PartTagContext;
    [[nodiscard]] std::expected<AnimationTags, StarException> animation_tags_(SampleView sample) const;
    [[nodiscard]] std::expected<String, StarException>
    query_apply_part_tags_(String const& partName, String apply, SampleView sample) const;
    [[nodiscard]] std::expected<float, StarException>
    query_current_rotation_angle_(String const& rotationGroup, SampleView sample) const;
    [[nodiscard]] std::expected<List<Drawable>, StarException>
    query_drawables_(Vec2F const& translate, SampleView sample) const;
    [[nodiscard]] std::expected<List<std::pair<Drawable, float>>, StarException>
    query_drawables_with_z_level_(Vec2F const& translate, SampleView sample) const;
    template <typename Output>
    requires(std::same_as<Output, Drawable> || std::same_as<Output, std::pair<Drawable, float>>)
    [[nodiscard]] std::expected<void, StarException>
    collect_drawables_(List<Output>& drawables, Vec2F const& translate, SampleView sample,
                       std::optional<std::reference_wrapper<List<Drawable>>> back = {}) const;
    [[nodiscard]] std::expected<void, StarException>
    append_light_sources_(List<LightSource>& lights, Vec2F const& translate,
                          SampleView sample) const;

    struct RotationGroup {
        float angularVelocity;
        Vec2F rotationCenter;

        NetElementFloat targetAngle;
        float currentAngle = 0;
        float previousAngle = 0;

        NetElementEvent netImmediateEvent;
    };

    struct TransformationGroup {
        Mat3F affine_transform() const;
        void set_affine_transform(Mat3F const& matrix);

        Mat3F local_affine_transform() const;
        void set_local_affine_transform(Mat3F const& matrix);

        Mat3F animation_affine_transform() const;
        void set_animation_affine_transform(Mat3F const& matrix);

        bool interpolated;

        Mat3F localTransform;
        std::size_t presentationIndex = 0;
        Mat3F previousTransform;
        Mat3F currentTransform;
        Mat3F previousLocalTransform;
        Mat3F currentLocalTransform;
        Mat3F animationBaseTransform = Mat3F::identity();
        bool presentationHistory = false;

        NetElementFloat xTranslation;
        NetElementFloat yTranslation;
        NetElementFloat xScale;
        NetElementFloat yScale;
        NetElementFloat xShear;
        NetElementFloat yShear;

        float xTranslationAnimation;
        float yTranslationAnimation;
        float xScaleAnimation;
        float yScaleAnimation;
        float xShearAnimation;
        float yShearAnimation;
    };

    // Only a tripped circuit needs the discrete pose that failed. Never copy
    // presentation failures into an animator cloned from the same configuration.
    struct TransformCircuit {
        struct Frame {
            std::shared_ptr<AnimatedPartSet::State const> state;
            unsigned current;
            unsigned next;
        };
        FaultCircuit circuit;
        std::vector<Frame> frames;
        bool sampled = false;

        TransformCircuit() = default;
        TransformCircuit(TransformCircuit const&) {}
        TransformCircuit& operator=(TransformCircuit const&) {
            circuit.success();
            frames.clear();
            return *this;
        }
    };
    template <typename Prepare>
    [[nodiscard]] std::expected<bool, StarException>
    prepare_transform_(TransformCircuit& fault, SampleView sample, std::string_view operation,
                       Prepare&& prepare) const;

    struct ParticleEmitter {
        struct ParticleConfig {
            ParticleVariantCreator creator;
            unsigned count;
            Vec2F offset;
            bool flip;
        };

        NetElementFloat emissionRate;
        float emissionRateVariance = 0;
        NetElementData<RectF> offsetRegion;
        std::optional<String> anchorPart;
        StringList transformationGroups;
        std::optional<String> rotationGroup;
        std::optional<Vec2F> rotationCenter;

        List<ParticleConfig> particleList;

        NetElementBool active;
        NetElementUInt burstCount;
        NetElementUInt randomSelectCount;
        NetElementEvent burstEvent;

        float timer = 0;
        bool invalidConfig = false;
        TransformCircuit transformFault;
    };

    struct Light {
        NetElementBool active;
        NetElementFloat xPosition;
        NetElementFloat yPosition;
        NetElementData<Color> color;
        NetElementFloat pointAngle;
        std::optional<String> anchorPart;
        StringList transformationGroups;
        std::optional<String> rotationGroup;
        std::optional<Vec2F> rotationCenter;

        std::optional<PeriodicFunction<float>> flicker;
        bool pointLight;
        float pointBeam;
        float beamAmbience;
        mutable TransformCircuit transformFault;
    };

    enum class SoundSignal { Play, StopAll };

    struct Sound {
        float rangeMultiplier = 1;
        NetElementData<StringList> soundPool;
        NetElementFloat xPosition;
        NetElementFloat yPosition;
        NetElementFloat volumeTarget;
        NetElementFloat volumeRampTime;
        NetElementFloat pitchMultiplierTarget;
        NetElementFloat pitchMultiplierRampTime;
        NetElementInt loops;
        NetElementSignal<SoundSignal> signals;
        List<SoundSignal> retrySignals;
        std::size_t nextRetrySignal = 0;
    };

    [[nodiscard]] std::expected<std::shared_ptr<AudioInstance>, StarException>
    load_sound_(String const& path) const;
    [[nodiscard]] std::expected<void, StarException>
    update_state_sounds_(DynamicTarget& target, String const& name,
                         AnimatedPartSet::ActiveStateInformation const& state) const;
    [[nodiscard]] std::expected<void, StarException>
    update_independent_sounds_(DynamicTarget& target);

    struct Effect {
        String type;
        float time;
        Directives directives;

        NetElementBool enabled;
        float timer;
    };

    struct StateInfo {
        NetElementSize stateIndex;
        NetElementEvent startedEvent;
        bool wasUpdated;
        NetElementBool reverse;
    };

    [[nodiscard]] std::expected<void, StarException> setup_net_states_();
    [[nodiscard]] std::expected<void, StarException> load_config_(Json config, String relativePath);

    [[nodiscard]] std::expected<void, StarException> net_elements_need_load(bool full) override;
    [[nodiscard]] std::expected<void, StarException> net_elements_need_store() override;

    [[nodiscard]] static std::expected<Json, StarException>
    merge_includes_(Root& root, Json const& config, Json const& includes,
                    String const& relativePath, StringList& includeChain);
    [[nodiscard]] std::expected<Mat3F, StarException>
    animation_group_transformation_(String const& name, TransformationGroup const& group,
                                    Mat3F const& base, SampleView sample) const;

    std::reference_wrapper<Root> root_;
    String relativePath_;
    std::shared_ptr<AssetOrigin const> animationOrigin_;
    std::uint8_t animatorVersion_;

    AnimatedPartSet animatedParts_;
    std::uint64_t burstRevision_ = 0;
    OrderedHashMap<String, StateInfo> stateInfo_;
    OrderedHashMap<String, RotationGroup> rotationGroups_;
    OrderedHashMap<String, TransformationGroup> transformationGroups_;
    OrderedHashMap<String, ParticleEmitter> particleEmitters_;
    std::vector<std::size_t> particleSelection_;
    OrderedHashMap<String, Light> lights_;
    OrderedHashMap<String, Sound> sounds_;
    OrderedHashMap<String, Effect> effects_;

    NetElementData<Directives> processingDirectives_;
    NetElementFloat zoom_;

    NetElementBool flipped_;
    NetElementFloat flippedRelativeCenterLine_;

    NetElementFloat animationRate_;

    // Keep provenance on the value so even a delayed network replacement
    // discards it. Only the original string participates in replication.
    struct NetTag {
        String value;
        mutable ImageScriptSource script;

        friend auto operator<<(DataStream& stream, NetTag const& tag) {
            return stream << tag.value;
        }
        friend auto operator>>(DataStream& stream, NetTag& tag) {
            tag.script.reset();
            return stream >> tag.value;
        }
    };
    using NetTags = NetElementHashMap<String, NetTag>;
    static void set_net_tag_(NetTags& tags, String name, std::optional<String> value);
    NetTags globalTags_;
    StableStringMap<NetTags> partTags_;
    AnimationTags localTags_;

    HashMap<String, List<Drawable>> partDrawables_;

    struct CachedPartDrawable {
        // Keep the whole tag-expanded path, including frames and directives.
        // Relative paths resolve against the animator's fixed source path.
        String path;
        bool centered = true;
        Drawable drawable;
        // A source can change without changing the expanded path, and vice versa.
        AssetRenderPartPtr renderPart;
    };
    mutable StringMap<CachedPartDrawable> cachedPartDrawables_;

    struct ImageLayer {
        std::reference_wrapper<String const> name;
        std::reference_wrapper<JsonObject const> properties;
        std::reference_wrapper<String const> image;
        float z;
        std::optional<bool> centered, fullbright;
        SmallList<std::reference_wrapper<String const>, 2> groups;
        CachedPartDrawable cached;
    };
    struct ImageLayers {
        // Own the immutable properties borrowed by the ordered entries.
        std::shared_ptr<JsonObject const> source;
        bool flipped = false;
        std::vector<ImageLayer> ordered;
    };
    mutable std::unique_ptr<StableStringMap<ImageLayers>> imageLayers_;
    [[nodiscard]] std::expected<std::span<ImageLayer>, StarException>
    image_layers_(String const& part, Json const& source, bool flipped) const;
    struct Presentation {
        struct Group {
            Mat3F& local_transform(TransformationGroup const& group, float interpolation);

            std::optional<Mat3F> localTransform;
            std::optional<Mat3F> transform;
            Mat3F animationTransform;
            std::uint64_t stateGeneration = 0;
        };
        struct PartTransform {
            Mat3F transform;
            std::uint64_t poseGeneration = 0;
        };
        struct Tag {
            bool active = false;
            std::optional<String> value;
            AssetRenderPartPtr source;
            ImageScriptSource script;
        };
        struct Attachment {
            bool active = false;
            std::optional<std::reference_wrapper<List<Drawable> const>> drawables;
        };
        std::size_t users = 0;
        std::optional<bool> portraitFlip;
        // Zero is reserved for never-computed or invalid cache entries.
        std::uint64_t poseGeneration = 0;
        std::uint64_t stateGeneration = 0;
        AnimatedPartSet::Sample parts;
        std::vector<Group> groups;
        // Local part/anchor transforms only; consumers apply global zoom and flip.
        std::vector<PartTransform> partTransforms;
        HashMap<String, Tag> tags;
        // Borrow attachments; only the final transformed output copies Drawables.
        HashMap<String, Attachment> drawables;
        void invalidate_part_transforms();
        void invalidate_state();
    };
    // Appending slots never invalidates the references held by existing samples.
    mutable std::deque<Presentation> presentations_;
};

}  // namespace Star

export module star.networked_animator;

export namespace Star {
using ::Star::NetworkedAnimator;
using ::Star::NetworkedAnimatorExceptionTag;
using ::Star::NetworkedAnimatorException;
}  // namespace Star
