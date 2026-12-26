module;
import std;
import star.string;
import star.format;
import star.json;

import star.ordered_map;
import star.matrix3;

namespace Star {

struct AnimatedPartSetExceptionTag {
    static constexpr std::string_view name() {
        return "AnimatedPartSetException";
    }
};
using AnimatedPartSetException = StarError<AnimatedPartSetExceptionTag, StarException>;

template <typename Visitor, typename Value>
concept animation_visitor = requires(Visitor& visitor, String const& name, Value const& value) {
    { std::invoke(visitor, name, value) } -> std::same_as<std::expected<void, StarException>>;
};

// Defines a "animated" data set constructed in such a way that it is very
// useful for doing generic animations with lots of additional animation data.
// It is made up of two concepts, "states" and "parts".
//
// States:
//
// There are N "state types" defined, which each defines a set of mutually
// exclusive states that each "state type" can be in.  For example, one state
// type might be "movement", and the "movement" states might be "idle", "walk",
// and "run.  Another state type might be "attack" which could have as its
// states "idle", and "melee".  Each state type will have exactly one currently
// active state, so this class may, for example,  be in the total state of
// "movement:idle" and "attack:melee".  Each state within each state type is
// animated, so that over time the state frame increases and may loop around,
// or transition into another state so that that state type without interaction
// may go from "melee" to "idle" when the "melee" state animation is finished.
// This is defined by the individual state config in the configuration passed
// into the constructor.
//
// Parts:
//
// Each instance of this class also can have N "Parts" defined, which are
// groups of properties that "listen" to active states.  Each part can "listen"
// to one or more state types, and the first matching state x state type pair
// (in order of state type priority which is specified in the config) is
// chosen, and the properties from that state type and state are merged into
// the part to produce the final active part information.  Rather than having a
// single image or image set for each part, since this class is intended to be
// as generic as possible, all of this data is assumed to be queried from the
// part properties, so that things such as image data as well as other things
// like damage or collision polys can be stored along with the animation
// frames, the part state, the base part, whichever is most applicable.
class AnimatedPartSet {
public:
    struct ActiveStateInformation {
        String stateTypeName;
        String stateName;
        float timer = 0;
        unsigned frame = 0;
        float frameProgress = 0;
        JsonObject properties;
        bool reverse = false;
        unsigned nextFrame = 0;
        JsonObject nextProperties;
    };

    struct AffinePose {
        Mat3F animation_affine_transform() const;
        void set_animation_affine_transform(Mat3F const& matrix);

        float xTranslationAnimation = 0;
        float yTranslationAnimation = 0;
        float xScaleAnimation = 1;
        float yScaleAnimation = 1;
        float xShearAnimation = 0;
        float yShearAnimation = 0;
    };

    struct ActivePartInformation : AffinePose {
        String partName;
        // If a state match is found, this will be set.
        std::optional<ActiveStateInformation> activeState;
        JsonObject properties;
        JsonObject nextProperties;
    };

    enum AnimationMode { End, Loop, Transition };

    struct State {
        unsigned frames;
        float cycle;
        AnimationMode animationMode;
        String transitionState;
        JsonObject stateProperties;
        JsonObject stateFrameProperties;
    };

    struct StateType {
        float priority;
        bool enabled;
        String defaultState;
        JsonObject stateTypeProperties;
        OrderedHashMap<String, std::shared_ptr<State const>> states;

        // Lazily refreshed frame information; state changes still require nonconst access.
        mutable ActiveStateInformation activeState;
        std::shared_ptr<State const> activeStateReference;
        mutable bool activeStateDirty;
        mutable std::shared_ptr<State const> propertyState;
        mutable unsigned propertyFrame = 0;
        mutable unsigned propertyNextFrame = 0;
        float previousTimer = 0;
        float timerAdvance = 0;
        std::size_t presentationIndex = 0;
    };

    struct PartState {
        JsonObject partStateProperties;
        JsonObject partStateFrameProperties;
    };

    struct Part {
        JsonObject partProperties;
        StringMap<StringMap<PartState>> partStates;

        // Derived from part properties and the currently active state.
        mutable ActivePartInformation activePart;
        mutable bool activePartDirty = true;
        mutable std::size_t presentationIndex = std::numeric_limits<std::size_t>::max();
        mutable AffinePose activePartBasePose;
    };

    // Reusable derived data owned by one visual view, never by logical state.
    struct Sample {
        struct StateCache {
            ActiveStateInformation state;
            bool dirty = true;
            bool initialized = false;
            std::shared_ptr<State const> overrideState;
            std::shared_ptr<State const> propertyState;
            unsigned propertyFrame = 0;
            unsigned propertyNextFrame = 0;
        };
        struct TransformEndpoints {
            AffinePose base;
            AffinePose current;
            std::optional<AffinePose> next;
        };
        struct PartCache {
            ActivePartInformation part;
            std::uint64_t generation = 0;
            // Keys describe discrete sources only; timing and affine interpolation
            // are refreshed whenever this sample is prepared.
            TransformEndpoints transforms;
            std::shared_ptr<State const> state;
            unsigned frame = 0;
            unsigned nextFrame = 0;
            bool propertiesValid = false;
        };
        float interpolation = 1;
        bool logicalReset = false;
        std::vector<StateCache> states;
        std::vector<PartCache> parts;
        std::uint64_t partGeneration = 0;
        std::shared_ptr<JsonObject const> configuration;
        std::uint8_t animatorVersion = 0;
        std::uint64_t ownerId = 0;
    };

    AnimatedPartSet();
    AnimatedPartSet(AnimatedPartSet const&) = default;
    AnimatedPartSet(AnimatedPartSet&&) = default;
    AnimatedPartSet& operator=(AnimatedPartSet const& other);
    AnimatedPartSet& operator=(AnimatedPartSet&& other);
    [[nodiscard]] static std::expected<AnimatedPartSet, StarException>
    create(Json config, std::uint8_t animatorVersion);

    // Reuses a view's storage and initializes it from the current logical endpoints.
    void prepare_sample(Sample& sample, float interpolation) const;
    [[nodiscard]] std::expected<bool, StarException>
    set_presentation_state(String const& stateTypeName, String const& stateName, bool alwaysStart,
                           bool reverse, Sample& sample) const;

    // Returns the available state types.
    StringList state_types() const;

    // If a state type is disabled, no parts will match against it even
    // if they have entries for that state type.
    [[nodiscard]] std::expected<void, StarException>
    set_state_type_enabled(String const& stateTypeName, bool enabled);
    [[nodiscard]] std::expected<void, StarException>
    set_enabled_state_types(StringList const& stateTypeNames);
    [[nodiscard]] std::expected<bool, StarException>
    state_type_enabled(String const& stateTypeName) const;

    // Returns the available states for the given state type.
    [[nodiscard]] std::expected<StringList, StarException>
    states(String const& stateTypeName) const;

    StringList part_names() const;

    // Sets the active state for this state type.  If the state is different than
    // the previously set state, will start the new states animation off at the
    // beginning.  If alwaysStart is true, then starts the state animation off at
    // the beginning even if no state change has occurred.  Returns true if a
    // state animation reset was done.
    [[nodiscard]] std::expected<bool, StarException> set_active_state(String const& stateTypeName,
                                                                      String const& stateName,
                                                                      bool alwaysStart = false,
                                                                      bool reverse = false);

    // Restart this given state type's timer off at the beginning.
    [[nodiscard]] std::expected<void, StarException> restart_state(String const& stateTypeName);

    [[nodiscard]] std::expected<std::reference_wrapper<ActiveStateInformation const>, StarException>
    active_state(String const& stateTypeName) const;
    [[nodiscard]] std::expected<std::reference_wrapper<ActiveStateInformation const>, StarException>
    active_state(String const& stateTypeName, Sample& sample) const;
    [[nodiscard]] std::expected<std::reference_wrapper<ActivePartInformation const>, StarException>
    active_part(String const& partName) const;
    [[nodiscard]] std::expected<std::reference_wrapper<ActivePartInformation const>, StarException>
    active_part(String const& partName, Sample& sample) const;
    // The part must belong to this set, as returned by const_parts().
    [[nodiscard]] std::expected<std::reference_wrapper<ActivePartInformation const>, StarException>
    active_part(Part const& part) const;
    [[nodiscard]] std::expected<std::reference_wrapper<ActivePartInformation const>, StarException>
    active_part(Part const& part, Sample& sample) const;
    [[nodiscard]] std::expected<std::reference_wrapper<State const>, StarException>
    get_state(String const& stateTypeName, String const& stateName) const;

    StringMap<Part> const& const_parts() const;
    StringMap<Part>& parts();

    [[nodiscard]] std::expected<void, StarException> for_each_active_state(std::nullptr_t) const {
        return std::unexpected(AnimatedPartSetException("Empty active-state callback"));
    }
    [[nodiscard]] std::expected<void, StarException> for_each_active_state(std::nullptr_t,
                                                                           Sample&) const {
        return std::unexpected(AnimatedPartSetException("Empty active-state callback"));
    }

    // Function will be given the name of each state type, and the
    // ActiveStateInformation for the active state for that state type.
    template <typename Visitor>
    requires animation_visitor<Visitor, ActiveStateInformation>
    [[nodiscard]] std::expected<void, StarException>
    for_each_active_state(Visitor&& visitor) const {
        return visit_states_(visitor, std::nullopt);
    }
    template <typename Visitor>
    requires animation_visitor<Visitor, ActiveStateInformation>
    [[nodiscard]] std::expected<void, StarException> for_each_active_state(Visitor&& visitor,
                                                                           Sample& sample) const {
        return visit_states_(visitor, std::ref(sample));
    }

    [[nodiscard]] std::expected<void, StarException> for_each_active_part(std::nullptr_t) const {
        return std::unexpected(AnimatedPartSetException("Empty active-part callback"));
    }
    [[nodiscard]] std::expected<void, StarException> for_each_active_part(std::nullptr_t,
                                                                          Sample&) const {
        return std::unexpected(AnimatedPartSetException("Empty active-part callback"));
    }

    // Function will be given the name of each part, and the
    // ActivePartInformation for the active part.
    template <typename Visitor>
    requires animation_visitor<Visitor, ActivePartInformation>
    [[nodiscard]] std::expected<void, StarException> for_each_active_part(Visitor&& visitor) const {
        return visit_parts_(visitor, std::nullopt);
    }
    template <typename Visitor>
    requires animation_visitor<Visitor, ActivePartInformation>
    [[nodiscard]] std::expected<void, StarException> for_each_active_part(Visitor&& visitor,
                                                                          Sample& sample) const {
        return visit_parts_(visitor, std::ref(sample));
    }

    // Useful for serializing state changes.  Since each set of states for a
    // state type is ordered, it is possible to simply serialize and deserialize
    // the state index for that state type.
    [[nodiscard]] std::expected<std::size_t, StarException>
    active_state_index(String const& stateTypeName) const;
    [[nodiscard]] std::expected<bool, StarException>
    active_state_reverse(String const& stateTypeName) const;
    [[nodiscard]] std::expected<bool, StarException>
    set_active_state_index(String const& stateTypeName, std::size_t stateIndex,
                           bool alwaysStart = false, bool reverse = false);

    // Animate each state type forward 'dt' time, and either change state frames
    // or transition to new states, depending on the config.
    [[nodiscard]] std::expected<void, StarException> update(float dt);

    // Pushes all the animations into their final state
    [[nodiscard]] std::expected<void, StarException> finish_animations();

    std::uint8_t version() const;

    [[nodiscard]] std::expected<Json, StarException>
    get_state_frame_property(String const& stateType, String const& propertyName,
                             String const& state, int frame) const;
    [[nodiscard]] std::expected<Json, StarException>
    get_part_state_frame_property(String const& partName, String const& propertyName,
                                  String const& stateType, String const& state, int frame) const;
private:
    friend class NetworkedAnimator;
    // Prepare all terminal cursors in scratch; publish only after the enclosing pose succeeds.
    [[nodiscard]] std::expected<void, StarException> stage_finished_states_(Sample& sample) const;
    void commit_finished_states_(Sample const& sample);
    struct SampleIdentity {
        SampleIdentity();
        SampleIdentity(SampleIdentity const&) : SampleIdentity() {}
        std::uint64_t value;
    };
    SampleIdentity sampleIdentity_;
    bool sample_prepared_(Sample const& sample) const;
    static void invalidate_sample_parts_(Sample& sample);
    void invalidate_logical_parts_();
    [[nodiscard]] std::expected<std::reference_wrapper<ActiveStateInformation const>, StarException>
    resolve_state_(StateType const& entry,
                   std::optional<std::reference_wrapper<Sample>> sample) const;
    [[nodiscard]] std::expected<std::reference_wrapper<ActivePartInformation const>, StarException>
    resolve_part_(Part const& entry, std::optional<std::reference_wrapper<Sample>> sample) const;

    template <typename Visitor>
    requires animation_visitor<Visitor, ActiveStateInformation>
    [[nodiscard]] std::expected<void, StarException>
    visit_states_(Visitor& visitor, std::optional<std::reference_wrapper<Sample>> sample) const {
        if constexpr (requires { static_cast<bool>(visitor); }) {
            if (!static_cast<bool>(visitor))
                return std::unexpected(AnimatedPartSetException("Empty active-state callback"));
        }
        if (sample && !sample_prepared_(sample->get()))
            return std::unexpected(AnimatedPartSetException("Unprepared animation sample"));
        for (auto const& [name, entry] : stateTypes_) {
            auto active = resolve_state_(entry, sample);
            if (!active)
                return std::unexpected(std::move(active.error()));
            auto called = std::invoke(visitor, name, active->get());
            if (!called)
                return std::unexpected(std::move(called.error()));
        }
        return {};
    }

    template <typename Visitor>
    requires animation_visitor<Visitor, ActivePartInformation>
    [[nodiscard]] std::expected<void, StarException>
    visit_parts_(Visitor& visitor, std::optional<std::reference_wrapper<Sample>> sample) const {
        if constexpr (requires { static_cast<bool>(visitor); }) {
            if (!static_cast<bool>(visitor))
                return std::unexpected(AnimatedPartSetException("Empty active-part callback"));
        }
        if (sample && !sample_prepared_(sample->get()))
            return std::unexpected(AnimatedPartSetException("Unprepared animation sample"));
        for (auto const& [name, entry] : parts_) {
            auto active = resolve_part_(entry, sample);
            if (!active)
                return std::unexpected(std::move(active.error()));
            auto called = std::invoke(visitor, name, active->get());
            if (!called)
                return std::unexpected(std::move(called.error()));
        }
        return {};
    }
    [[nodiscard]] static std::expected<AnimationMode, StarException>
    string_to_animation_mode_(String const& string);

    [[nodiscard]] std::expected<void, StarException>
    freshen_active_state_(StateType const& stateType,
                          std::optional<std::reference_wrapper<Sample>> sample) const;
    [[nodiscard]] std::expected<void, StarException>
    freshen_active_part_(Part const& part,
                         std::optional<std::reference_wrapper<Sample>> sample) const;

    OrderedHashMap<String, StateType> stateTypes_;
    StringMap<Part> parts_;

    std::uint8_t animatorVersion_ = 0;
    // Logical cursor discontinuities only. Display overrides never advance this.
    std::uint64_t stateRevision_ = 0;
    // Retain the immutable input for sample identity without allocating an ID.
    std::shared_ptr<JsonObject const> sampleConfiguration_;
    // A retained reference to the map survives assignment; exposure is sticky.
    bool mutablePartsExposed_ = false;
};

}  // namespace Star

export module star.animated_part_set;

export namespace Star {
using ::Star::AnimatedPartSetExceptionTag;
using ::Star::AnimatedPartSetException;
using ::Star::AnimatedPartSet;
}  // namespace Star
