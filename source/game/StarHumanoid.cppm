module;
import star.format;
import std;
import star.json;
import star.data_stream;
import star.game_types;
import star.string;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.bi_map;
import star.random;
import star.periodic_function;
import star.ordered_map;
import star.vector;
import star.audio;
import star.map;
import star.set;

import star.drawable;
import star.animation;
import star.particle;
import star.animated_part_set;
import star.mixer;
import star.light_source;
import star.networked_animator;

import star.net_element_containers;
import star.net_element_sync_group;

import star.net_compatibility;
import star.array;
namespace Star {
class Root;
class ItemDatabase;

// Required for render_dummy
class ArmorItem;
class HeadArmor;
class ChestArmor;
class LegsArmor;
class BackArmor;

struct Dance;
struct DanceStep;

template <typename T>
concept humanoid_pose_animator =
    std::same_as<T, NetworkedAnimator> || std::same_as<T, NetworkedAnimator::Sample>;

// Row order is shared by NPC wire ordinals and humanoid.config timing arrays.
enum class HumanoidEmote {
    Idle,
    Blabbering,
    Shouting,
    Happy,
    Sad,
    Neutral,
    Laugh,
    Annoyed,
    Oh,
    Oooh,
    Blink,
    Wink,
    Eat,
    Sleep
};

// Keep the distinct native type for modules that overload on HumanoidHand.
enum class HumanoidHand {
    Idle,
    Blabbering,
    Shouting,
    Happy,
    Sad,
    Neutral,
    Laugh,
    Annoyed,
    Oh,
    Oooh,
    Blink,
    Wink,
    Eat,
    Sleep
};

struct EmoteDescription {
    HumanoidEmote state;
    std::string_view name;
    std::string_view frame;
    bool cyclic;
};
inline constexpr std::array
    EMOTE_DESCRIPTIONS{EmoteDescription{HumanoidEmote::Idle, "Idle", "idle", false},
                       EmoteDescription{HumanoidEmote::Blabbering, "Blabbering", "blabber", true},
                       EmoteDescription{HumanoidEmote::Shouting, "Shouting", "shout", true},
                       EmoteDescription{HumanoidEmote::Happy, "Happy", "happy", false},
                       EmoteDescription{HumanoidEmote::Sad, "Sad", "sad", true},
                       EmoteDescription{HumanoidEmote::Neutral, "NEUTRAL", "neutral", false},
                       EmoteDescription{HumanoidEmote::Laugh, "Laugh", "laugh", true},
                       EmoteDescription{HumanoidEmote::Annoyed, "Annoyed", "annoyed", false},
                       EmoteDescription{HumanoidEmote::Oh, "Oh", "oh", false},
                       EmoteDescription{HumanoidEmote::Oooh, "OOOH", "oooh", false},
                       EmoteDescription{HumanoidEmote::Blink, "Blink", "blink", false},
                       EmoteDescription{HumanoidEmote::Wink, "Wink", "wink", false},
                       EmoteDescription{HumanoidEmote::Eat, "Eat", "eat", true},
                       EmoteDescription{HumanoidEmote::Sleep, "Sleep", "sleep", true}};
inline constexpr std::size_t EMOTE_SIZE = EMOTE_DESCRIPTIONS.size();
static_assert([] {
    for (std::size_t i = 0; i < EMOTE_SIZE; ++i)
        if (static_cast<std::size_t>(EMOTE_DESCRIPTIONS[i].state) != i)
            return false;
    return EMOTE_SIZE == static_cast<std::size_t>(HumanoidEmote::Sleep) + 1;
}());
consteval auto humanoid_emote_names(std::string_view EmoteDescription::* field) {
    std::array<std::pair<HumanoidEmote, std::string_view>, EMOTE_SIZE> names;
    for (std::size_t i = 0; i < EMOTE_SIZE; ++i) {
        auto const& description = EMOTE_DESCRIPTIONS[i];
        names[i] = {description.state, description.*field};
    }
    return sorted_enum_names(names);
}
inline constexpr auto HUMANOID_EMOTE_NAMES = humanoid_emote_names(&EmoteDescription::name);

struct Personality {
    String idle = "idle.1";
    String armIdle = "idle.1";
    Vec2F headOffset = Vec2F();
    Vec2F armOffset = Vec2F();
};

[[nodiscard]] std::expected<Personality, StarException> parse_personality_array(Json const& config);

[[nodiscard]] std::expected<std::reference_wrapper<Personality>, StarException>
parse_personality(Personality& personality, Json const& config);
[[nodiscard]] std::expected<Personality, StarException> parse_personality(Json const& config);

Json json_from_personality(Personality const& personality);

struct HumanoidIdentity {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, HumanoidIdentity& identity);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, HumanoidIdentity const& identity);
    explicit HumanoidIdentity();
    [[nodiscard]] static std::expected<HumanoidIdentity, StarException> create(Json config);

    [[nodiscard]] std::expected<Json, StarException> to_json() const;

    String name;
    // Must have :idle[1-5], :sit, :duck, :walk[1-8], :run[1-8], :jump[1-4], and
    // :fall[1-4]
    String species;
    Gender gender;

    String hairGroup;
    // Must have :normal and :climb
    String hairType;
    Directives hairDirectives;
    Directives bodyDirectives;
    Directives emoteDirectives;
    String facialHairGroup;
    String facialHairType;
    Directives facialHairDirectives;
    String facialMaskGroup;
    String facialMaskType;
    Directives facialMaskDirectives;

    Personality personality;
    Vec4B color;

    std::optional<String> imagePath;

    // Local provenance is indexed by the identity field, never by image text.
    // It does not participate in the identity JSON or the wire format.
    struct ImageSources {
        ImageScriptSource get(std::string_view field) const;
        void set(std::string_view field, ImageScriptSource const& source);

        std::map<std::string, ImageScriptSource, std::less<>> fields;
    };
    ImageSources imageSources;
    void record_image_changes(HumanoidIdentity const& previous);
};

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, HumanoidIdentity& identity);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, HumanoidIdentity const& identity);

class Humanoid {
public:
    enum State {
        Idle,      // 1 idle frame
        Walk,      // 8 walking frames
        Run,       // 8 run frames
        Jump,      // 4 jump frames
        Fall,      // 4 fall frames
        Swim,      // 7 swim frames
        SwimIdle,  // 2 swim idle frame
        Duck,      // 1 ducking frame
        Sit,       // 1 sitting frame
        Lay,       // 1 laying frame
        state_size
    };
    inline static constexpr auto STATE_NAMES =
        sorted_enum_names(std::to_array<std::pair<State, std::string_view>>({
            {State::Idle, "idle"},
            {State::Walk, "walk"},
            {State::Run, "run"},
            {State::Jump, "jump"},
            {State::Fall, "fall"},
            {State::Swim, "swim"},
            {State::SwimIdle, "swimIdle"},
            {State::Duck, "duck"},
            {State::Sit, "sit"},
            {State::Lay, "lay"},
        }));

    [[nodiscard]] static std::expected<std::shared_ptr<Humanoid>, StarException> create(Root& root);
    [[nodiscard]] static std::expected<std::shared_ptr<Humanoid>, StarException>
    create(Root& root, Json const& config);
    [[nodiscard]] static std::expected<std::shared_ptr<Humanoid>, StarException>
    create(Root& root, HumanoidIdentity const& identity, JsonObject parameters = JsonObject(),
           Json config = Json(),
           std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog = std::nullopt);
    [[nodiscard]] static std::expected<std::shared_ptr<Humanoid>, StarException>
    create(Humanoid const& humanoid);
    Humanoid& operator=(Humanoid const&) = delete;

    struct HumanoidTiming {
        HumanoidTiming() = default;
        [[nodiscard]] static std::expected<HumanoidTiming, StarException> create(Root& root,
                                                                                 Json config = {});

        static bool cyclic_state(State state);
        static bool cyclic_emote_state(HumanoidEmote state);

        int state_seq(float timer, State state) const;
        int emote_state_seq(float timer, HumanoidEmote state) const;
        int generic_seq(float timer, float cycle, unsigned frames, bool cyclic) const;

        Array<float, state_size> stateCycle;
        Array<unsigned, state_size> stateFrames;

        Array<float, EMOTE_SIZE> emoteCycle;
        Array<unsigned, EMOTE_SIZE> emoteFrames;
    };

    [[nodiscard]] std::expected<void, StarException> set_identity(HumanoidIdentity const& identity);
    HumanoidIdentity const& identity() const;

    [[nodiscard]] std::expected<bool, StarException>
    load_config(Json merger = JsonObject(), std::optional<bool> unchangedBodyHidden = {});
    [[nodiscard]] std::expected<void, StarException> load_animation();
    [[nodiscard]] std::expected<void, StarException> set_humanoid_parameters(JsonObject parameters);

    // All of the image identifiers here are meant to be image *base* names, with
    // a collection of frames specific to each piece.  If an image is set to
    // empty string, it is disabled.
    struct WornAny {
        Directives directives;
        String frameset;
        bool rotateWithHead = false;
        bool bypassNude = false;
        bool fullbright = false;
        struct Tag {
            Tag(String text, ImageScriptSource source = {})
                : text(std::move(text)), source(std::move(source)) {}
            String text;
            ImageScriptSource source;
        };
        HashMap<String, Tag> animationTags = {};
        AssetRenderPartPtr renderPart;
    };

    // Must have :normal, climb
    struct WornHead : WornAny {
        Directives maskDirectives;
    };
    // Will have :run, :normal, and :duck
    struct WornChest : WornAny {
        String frontSleeveFrameset;
        String backSleeveFrameset;
        AssetRenderPartPtr frontSleevePart;
        AssetRenderPartPtr backSleevePart;
    };
    // Must have :idle, :duck, :walk[1-8], :run[1-8], :jump[1-4], :fall[1-4]
    struct WornLegs : WornAny {};
    // Must have :idle, :duck, :walk[1-8], :run[1-8], :jump[1-4], :fall[1-4]
    struct WornBack : WornAny {};

    using Wearable = std::variant<std::monostate, WornHead, WornChest, WornLegs, WornBack>;

    struct Fashion {
        // 8 vanilla + 12 extra slots
        Array<Wearable, 20> wearables;
        // below 3 are recalculated when rendering updated wearables, null-terminated
        Array<std::uint8_t, 20> wornHeads;
        // chests and leg layering is interchangeable
        Array<std::uint8_t, 20> wornChestsLegs;
        Array<std::uint8_t, 20> wornBacks;
        bool wornHeadsChanged = true;
        bool wornChestsLegsChanged = true;
        bool wornBacksChanged = true;
        DirectivesGroup helmetMaskDirectivesGroup;
        bool helmetMasksChanged = true;
    };

    template <typename T>
    requires(std::same_as<T, WornHead> || std::same_as<T, WornChest> || std::same_as<T, WornLegs> ||
             std::same_as<T, WornBack>)
    std::optional<std::reference_wrapper<T const>> get_last_wearable_of_type() const {
        for (std::size_t i = fashion_->wearables.size(); i != 0; --i) {
            auto const& wearable = fashion_->wearables[i - 1];
            if (std::holds_alternative<T>(wearable))
                return std::cref(std::get<T>(wearable));
        }
        return std::nullopt;
    }

    [[nodiscard]] std::expected<void, StarException> remove_wearable(std::uint8_t slot);
    [[nodiscard]] std::expected<void, StarException>
    set_wearable_from_head(std::uint8_t slot, HeadArmor const& head, Gender gender);
    [[nodiscard]] std::expected<void, StarException>
    set_wearable_from_chest(std::uint8_t slot, ChestArmor const& chest, Gender gender);
    [[nodiscard]] std::expected<void, StarException>
    set_wearable_from_legs(std::uint8_t slot, LegsArmor const& legs, Gender gender);
    [[nodiscard]] std::expected<void, StarException>
    set_wearable_from_back(std::uint8_t slot, BackArmor const& back, Gender gender);

    // Legacy getters for all of the above, returns last found
    Directives const& head_armor_directives() const;
    String const& head_armor_frameset() const;
    Directives const& chest_armor_directives() const;
    String const& chest_armor_frameset() const;
    String const& back_sleeve_frameset() const;
    String const& front_sleeve_frameset() const;
    Directives const& legs_armor_directives() const;
    String const& legs_armor_frameset() const;
    Directives const& back_armor_directives() const;
    String const& back_armor_frameset() const;

    [[nodiscard]] std::expected<void, StarException> set_state(State state);
    [[nodiscard]] std::expected<void, StarException> set_emote_state(HumanoidEmote state);
    [[nodiscard]] std::expected<void, StarException> set_dance(std::optional<String> const& name);
    void set_facing_direction(Direction facingDirection);
    [[nodiscard]] std::expected<void, StarException> set_moving_backwards(bool backwards);
    void set_head_rotation(float headRotation);
    void set_rotation(float rotation);
    void set_scale(Vec2F scale);

    void set_vapor_trail(bool enabled);

    State state() const;
    HumanoidEmote emote_state() const;
    std::optional<String> const& dance() const;
    [[nodiscard]] std::expected<bool, StarException> dance_cyclic_or_ended() const;
    Direction facing_direction() const;
    bool moving_backwards() const;

    // If not rotating, then the arms follow normal movement animation.  The
    // angle parameter should be in the range [-pi/2, pi/2] (the facing direction
    // should not be included in the angle).
    void set_hand_parameters(ToolHand hand, bool holdingItem, float angle, float itemAngle,
                             bool twoHanded, bool recoil, bool outsideOfHand,
                             bool snapPose = false);
    void set_hand_frame_overrides(ToolHand hand, StringView back, StringView front);
    void set_hand_drawables(ToolHand hand, List<Drawable> drawables);
    void set_hand_non_rotated_drawables(ToolHand hand, List<Drawable> drawables);
    bool hand_holding_item(ToolHand hand) const;

    // Updates the animation based on whatever the current animation state is,
    // wrapping or clamping animation time as appropriate.
    [[nodiscard]] std::expected<void, StarException>
    animate(float dt,
            std::optional<std::reference_wrapper<NetworkedAnimator::DynamicTarget>> dynamicTarget);

    // Logical pose is committed by ticks; visual queries use an explicit sampled view.
    [[nodiscard]] std::expected<void, StarException> prepare_animator_pose();
    [[nodiscard]] std::expected<void, StarException>
    prepare_animator_pose(NetworkedAnimator::Sample& sample, bool withItems = true);

    // Reset animation time to 0.0f
    [[nodiscard]] std::expected<void, StarException> reset_animation();

    // Renders to centered drawables (centered on the normal image center for the
    // player graphics), (in world space, not pixels)
    [[nodiscard]] std::expected<List<Drawable>, StarException>
    render(bool withItems = true, bool withRotationAndScale = true, float interpolation = 1.f);
    [[nodiscard]] std::expected<List<Drawable>, StarException>
    render(NetworkedAnimator::Sample& sample, bool withItems = true,
           bool withRotationAndScale = true);

    // Renders to centered drawables (centered on the normal image center for the
    // player graphics), (in pixels, not world space)
    [[nodiscard]] std::expected<List<Drawable>, StarException>
    render_portrait(PortraitMode mode) const;

    [[nodiscard]] std::expected<List<Drawable>, StarException> render_skull() const;

    [[nodiscard]] static std::expected<std::shared_ptr<Humanoid>, StarException>
    make_dummy(Root& root, Gender gender);
    // Renders to centered drawables (centered on the normal image center for the
    // player graphics), (in pixels, not world space)
    [[nodiscard]] std::expected<List<Drawable>, StarException>
    render_dummy(Gender gender,
                 std::optional<std::reference_wrapper<HeadArmor const>> head = std::nullopt,
                 std::optional<std::reference_wrapper<ChestArmor const>> chest = std::nullopt,
                 std::optional<std::reference_wrapper<LegsArmor const>> legs = std::nullopt,
                 std::optional<std::reference_wrapper<BackArmor const>> back = std::nullopt);

    [[nodiscard]] std::expected<Vec2F, StarException> hand_position(ToolHand hand,
                                                                    Vec2F const& offset) const;

    // Finds the arm position in world space if the humanoid was facing the given
    // direction and applying the given arm angle.  The offset given is from the
    // rotation center of the arm.
    [[nodiscard]] std::expected<Vec2F, StarException> arm_position(ToolHand hand,
                                                                   Direction facingDirection,
                                                                   float armAngle,
                                                                   Vec2F const& offset) const;

    // Gives the offset of the hand from the arm rotation center
    [[nodiscard]] std::expected<Vec2F, StarException> hand_offset(ToolHand hand,
                                                                  Direction facingDirection) const;

    [[nodiscard]] std::expected<Vec2F, StarException> arm_adjustment() const;

    [[nodiscard]] std::expected<Vec2F, StarException>
    mouth_offset(bool ignoreAdjustments = false) const;
    [[nodiscard]] std::expected<float, StarException> bob_y_offset(float interpolation = 1.f) const;
    [[nodiscard]] std::expected<Vec2F, StarException> feet_offset() const;

    [[nodiscard]] std::expected<Vec2F, StarException> head_armor_offset() const;
    [[nodiscard]] std::expected<Vec2F, StarException> chest_armor_offset() const;
    [[nodiscard]] std::expected<Vec2F, StarException> legs_armor_offset() const;
    [[nodiscard]] std::expected<Vec2F, StarException> back_armor_offset() const;

    String default_death_particles() const;
    [[nodiscard]] std::expected<List<Particle>, StarException> particles(String const& name) const;
    [[nodiscard]] std::expected<List<Particle>, StarException>
    death_particles(String const& name) const;

    Json const& default_movement_parameters() const;
    std::optional<Json> const& player_movement_parameters() const;

    String get_head_from_identity() const;
    String get_body_from_identity() const;
    String get_body_mask_from_identity() const;
    String get_body_head_mask_from_identity() const;
    String get_facial_emotes_from_identity() const;
    String get_hair_from_identity() const;
    String get_facial_hair_from_identity() const;
    String get_facial_mask_from_identity() const;
    String get_back_arm_from_identity() const;
    String get_front_arm_from_identity() const;
    String get_vapor_trail_frameset() const;

    std::optional<std::reference_wrapper<NetworkedAnimator>> networked_animator();
    std::optional<std::reference_wrapper<NetworkedAnimator const>> networked_animator() const;
    List<String> animation_scripts() const;

    [[nodiscard]] std::expected<Json, StarException> humanoid_config(bool withOverrides = true);

    // Extracts scalenearest from directives and returns the combined scale and
    // a new Directives without those scalenearest directives.
    [[nodiscard]] static std::expected<std::pair<Vec2F, Directives>, StarException>
    extract_scale_from_directives(Directives const& directives);
private:
    explicit Humanoid(Root& root);
    Humanoid(Humanoid const&) = default;
    Root& root_;
    struct HandDrawingInfo {
        List<Drawable> itemDrawables;
        List<Drawable> nonRotatedDrawables;
        bool holdingItem = false;
        float angle = 0.0f;
        float itemAngle = 0.0f;
        String backFrame;
        String frontFrame;
        Directives backDirectives;
        Directives frontDirectives;
        float frameAngleAdjust = 0.0f;
        bool recoil = false;
        bool outsideOfHand = false;
        bool snapPose = false;
    };

    HandDrawingInfo const& get_hand_(ToolHand hand) const;

    void wearable_removed_(Wearable const& wearable);

    inline static constexpr auto EMOTE_FRAME_NAMES = humanoid_emote_names(&EmoteDescription::frame);

    Directives const& get_body_directives_() const;
    Directives const& get_hair_directives_() const;
    Directives const& get_emote_directives_() const;
    Directives const& get_facial_hair_directives_() const;
    Directives const& get_facial_mask_directives_() const;
    DirectivesGroup const& get_helmet_mask_directives_group_() const;

    [[nodiscard]] std::expected<int, StarException> arm_frame_for_(int baseFrame) const;
    int body_frame_for_(int baseFrame) const;
    [[nodiscard]] std::expected<float, StarException> bob_for_body_frame_(int bodyFrame) const;

    struct CachedDance {
        std::shared_ptr<Dance const> definition;
        std::uint64_t generation = 0;
    };
    [[nodiscard]] std::expected<CachedDance, StarException> load_dance_(String const& name) const;
    [[nodiscard]] std::expected<std::optional<std::reference_wrapper<Dance const>>, StarException>
    current_dance_() const;
    [[nodiscard]] std::expected<std::optional<std::reference_wrapper<DanceStep const>>,
                                StarException>
    sample_dance_step_(float interpolation) const;
    [[nodiscard]] std::expected<std::optional<std::reference_wrapper<DanceStep const>>,
                                StarException>
    dance_step_at_(float timer) const;

    template <humanoid_pose_animator Animator>
    void refresh_wearables_(Fashion& fashion, Animator& animator) const;
    Vec2F base_head_offset_() const;
    template <humanoid_pose_animator Animator>
    [[nodiscard]] std::expected<void, StarException> apply_animator_pose_(
        Animator& animator, HandDrawingInfo const& frontHand, HandDrawingInfo const& backHand,
        float frontAngle, float backAngle, float headRotation,
        std::optional<std::reference_wrapper<DanceStep const>> danceStep, bool withItems);

    template <humanoid_pose_animator Animator>
    [[nodiscard]] std::expected<void, StarException>
    prepare_animator_pose_(Animator& animator, float interpolation, bool withItems);

    [[nodiscard]] std::expected<List<Drawable>, StarException>
    render_pose_(bool withItems, bool withRotationAndScale, float interpolation,
                 std::optional<std::reference_wrapper<NetworkedAnimator::Sample>> animator);

    struct Config {
        HumanoidTiming timing;
        Vec2F globalOffset;
        Vec2F headRunOffset;
        Vec2F headSwimOffset;
        Vec2F headDuckOffset;
        Vec2F headSitOffset;
        Vec2F headLayOffset;
        float runFallOffset = 0.0f;
        float duckOffset = 0.0f;
        float sitOffset = 0.0f;
        float layOffset = 0.0f;
        Vec2F recoilOffset;
        Vec2F mouthOffset;
        Vec2F feetOffset;

        Vec2F headArmorOffset;
        Vec2F chestArmorOffset;
        Vec2F legsArmorOffset;
        Vec2F backArmorOffset;

        bool useBodyMask = false;
        bool useBodyHeadMask = false;

        bool bodyHidden = false;

        List<int> armWalkSeq;
        List<int> armRunSeq;
        List<float> walkBob;
        List<float> runBob;
        List<float> swimBob;
        float jumpBob = 0.0f;
        Vec2F frontArmRotationCenter;
        Vec2F backArmRotationCenter;
        Vec2F frontHandPosition;
        Vec2F backArmOffset;

        Vec2F headRotationCenter;
        bool bodyFullbright = false;
        unsigned vaporTrailFrames = 0;
        float vaporTrailCycle = 0.0f;
        Json particleEmitters;
        String defaultDeathParticles;
        Json defaultMovementParameters;
        std::optional<Json> playerMovementParameters;
    };

    [[nodiscard]] std::expected<bool, StarException> apply_config_(Json const& config);
    Config config_;
    Json baseConfig_;
    Json mergeConfig_;

    struct Framesets {
        String head, body, bodyMask, bodyHeadMask, backArm, frontArm;
        String emote, hair, facialHair, facialMask, vaporTrail;
        HumanoidIdentity::ImageSources sources;
    };
    struct DirectionalTag {
        String name, right, left;
        ImageScriptSource rightSource, leftSource;
    };
    struct IdentityTemplates {
        StringMap<String> tags;
        StringMap<String> framesets;
        HumanoidIdentity::ImageSources tagSources, framesetSources;
    };
    [[nodiscard]] std::expected<void, StarException>
    resolve_identity_(HumanoidIdentity const& identity, IdentityTemplates const& templates);
    IdentityTemplates templates_;
    Framesets framesets_;
    std::shared_ptr<Framesets const> flippedFramesets_;
    List<DirectionalTag> directionalTags_;
    String animationDirectory_;
    bool identityReady_ = false;

    std::shared_ptr<Fashion> fashion_;

    State state_;
    HumanoidEmote emoteState_;
    std::optional<String> dance_;
    mutable CachedDance cachedDance_;
    Direction facingDirection_;
    bool movingBackwards_ = false;
    float headRotation_ = 0.0f;
    float headRotationTarget_ = 0.0f;
    float rotation_ = 0.0f;
    Vec2F scale_;
    bool drawVaporTrail_ = false;

    HandDrawingInfo primaryHand_;
    HandDrawingInfo altHand_;

    bool twoHanded_ = false;

    HumanoidIdentity identity_;

    float animationTimer_ = 0.0f;
    float emoteAnimationTimer_ = 0.0f;
    float danceTimer_ = 0;
    float previousAnimationTimer_ = 0;
    float previousEmoteAnimationTimer_ = 0;
    float previousDanceTimer_ = 0;
    struct PresentationPose {
        struct Grip {
            float angle = 0;
            float itemAngle = 0;
            bool holding = false;
        };
        float headRotation = 0;
        float rotation = 0;
        Vec2F scale = Vec2F::filled(1.f);
        Grip primary;
        Grip alt;
        Direction facing = Direction::Left;
        bool twoHanded = false;
    };
    PresentationPose previousPose_;
    PresentationPose currentPose_;
    bool presentationHistory_ = false;

    struct SampledHand {
        HandDrawingInfo const& hand;
        float angle;
        std::optional<float> previousItemAngle;

        float item_angle(float interpolation) const;
    };
    struct SampledHands {
        SampledHand front;
        SampledHand back;
    };
    SampledHands sample_hands_(float interpolation) const;

    bool useAnimation_ = false;
    std::size_t legacyLayerCount_ = 0;

    std::shared_ptr<NetworkedAnimator> networkedAnimator_;

    List<String> animationScripts_;

    struct AnimationStateArgs {
        String state;
        bool startNew;
        bool reverse;
    };
    using AnimationGroup = HashMap<String, AnimationStateArgs>;
    using AnimationGroupRef = std::optional<std::reference_wrapper<AnimationGroup const>>;
    AnimationGroupRef movement_animation_group_(State state, bool backwards) const;
    template <humanoid_pose_animator Animator>
    [[nodiscard]] static std::expected<void, StarException>
    apply_animation_group_(Animator& animator, AnimationGroupRef group, bool restart);
    HashMap<Humanoid::State, HashMap<String, AnimationStateArgs>> animationStates_;
    HashMap<Humanoid::State, HashMap<String, AnimationStateArgs>> animationStatesBackwards_;
    HashMap<HumanoidEmote, HashMap<String, AnimationStateArgs>> emoteAnimationStates_;
    HashMap<PortraitMode, HashMap<String, AnimationStateArgs>> portraitAnimationStates_;

    std::pair<String, String> headRotationPoint_;
    std::pair<String, String> frontArmRotationPoint_;
    std::pair<String, String> backArmRotationPoint_;

    String frontItemPart_;
    String backItemPart_;

    std::pair<String, String> mouthOffsetPoint_;
    std::pair<String, String> headArmorOffsetPoint_;
    std::pair<String, String> chestArmorOffsetPoint_;
    std::pair<String, String> legsArmorOffsetPoint_;
    std::pair<String, String> backArmorOffsetPoint_;
    std::pair<String, String> feetOffsetPoint_;
    std::pair<String, String> throwPoint_;
    std::pair<String, String> interactPoint_;
};

// this is because species can be changed on the fly and therefore the humanoid needs to re-initialize as the new species when it changes
// therefore we need to have these in a dynamic group in players and NPCs for the sake of the networked animator not breaking the game
class NetHumanoid : public NetElementSyncGroup {
public:
    [[nodiscard]] static std::expected<std::shared_ptr<NetHumanoid>, StarException>
    create(Root& root);
    [[nodiscard]] static std::expected<std::shared_ptr<NetHumanoid>, StarException>
    create(Root& root, HumanoidIdentity identity, JsonObject parameters = JsonObject(),
           Json config = Json());

    [[nodiscard]] std::expected<void, StarException>
    net_store(DataStream& ds, NetCompatibilityRules rules = {}) const override;
    [[nodiscard]] std::expected<void, StarException> net_load(DataStream& ds,
                                                              NetCompatibilityRules rules) override;

    [[nodiscard]] std::expected<void, StarException> net_elements_need_load(bool full) override;
    [[nodiscard]] std::expected<void, StarException> net_elements_need_store() override;

    std::shared_ptr<Humanoid> humanoid();
    [[nodiscard]] std::expected<void, StarException> set_humanoid_parameters(JsonObject parameters);
    JsonObject humanoid_parameters();
private:
    explicit NetHumanoid(Root& root);
    Root& root_;
    [[nodiscard]] std::expected<void, StarException> setup_net_elements_();

    Json config_;
    NetElementHashMap<String, Json> humanoidParameters_;
    std::shared_ptr<Humanoid> humanoid_;
};

}  // namespace Star

export module star.humanoid;

export namespace Star {
using ::Star::ArmorItem;
using ::Star::HeadArmor;
using ::Star::ChestArmor;
using ::Star::LegsArmor;
using ::Star::BackArmor;
using ::Star::Humanoid;
using ::Star::humanoid_pose_animator;
using ::Star::Dance;
using ::Star::HumanoidEmote;
using ::Star::EmoteDescription;
using ::Star::EMOTE_DESCRIPTIONS;
using ::Star::HUMANOID_EMOTE_NAMES;
using ::Star::EMOTE_SIZE;
using ::Star::HumanoidHand;
using ::Star::Personality;
using ::Star::parse_personality_array;
using ::Star::parse_personality;
using ::Star::json_from_personality;
using ::Star::HumanoidIdentity;
using ::Star::NetHumanoid;
}  // namespace Star
