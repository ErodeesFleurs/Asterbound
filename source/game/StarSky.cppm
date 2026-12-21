module;
import star.format;
import std;
import star.string;
import star.json;
import star.net_compatibility;
import star.byte_array;

import star.vector;
import star.celestial_coordinate;
import star.game_types;
import star.color;
import star.bi_map;
import star.sky_types;
import star.random;
import star.weighted_pool;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.animation;
import star.particle;
import star.weather_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.sky_parameters;
import star.sky_render_data;

import star.net_element_basic_fields;
import star.net_element_float_fields;
import star.net_element_group;
import star.net_element_top;

namespace Star {

class Clock;
class AudioInstance;
class Root;

// Sky objects, such as stars and orbiters, are given in a pseudo screen space,
// "view space", that does not take the pixel ratio into account.  "viewSize"
// is the size of this space,  expected to be the size of the screen *after*
// dividing by the pixel ratio.
class Sky {
    struct InitializeTag {};
public:
    Sky(InitializeTag, Root& root);

    [[nodiscard]] static std::expected<std::shared_ptr<Sky>, StarException> create(Root& root);
    [[nodiscard]] static std::expected<std::shared_ptr<Sky>, StarException>
    create(Root& root, SkyParameters const& skyParameters, bool inOrbit);

    // Controls the space sky "flight" system
    [[nodiscard]] std::expected<void, StarException>
    start_flying(bool enterHyperspace, bool startInWarp, Json settings = {});
    // Stops flying animation copying the new pertinant sky data from the given
    // sky, as though the sky as moved to a new world.
    [[nodiscard]] std::expected<void, StarException>
    stop_flying_at(std::optional<SkyParameters> destination);

    [[nodiscard]] std::expected<void, StarException> jump_to(SkyParameters parameters);

    [[nodiscard]] std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
    write_update(std::uint64_t fromVersion = 0, NetCompatibilityRules rules = {});
    [[nodiscard]] std::expected<void, StarException> read_update(ByteArray const& data,
                                                                 NetCompatibilityRules rules = {});

    // handles flying and warp state transitions
    void state_update();
    // Retain motion endpoints only for a displaying client, not a headless server.
    void begin_update();
    [[nodiscard]] std::expected<void, StarException> update(double dt);

    void set_type(SkyType type);
    SkyType type() const;

    bool in_space() const;

    std::uint64_t seed() const;

    float day_length() const;
    std::uint32_t day() const;
    float time_of_day() const;

    // Total time since the 0th day for this world.
    double epoch_time() const;
    void set_epoch_time(double epochTime);

    // Altitude is used to determine, in Atmospheric skies, the percentage of the
    // atmosphere to draw and how much like space it should appear.
    float altitude() const;
    void set_altitude(float altitude);

    // If a reference clock is set, then the epoch time is driven by the
    // reference clock rather than an internal timer
    void set_reference_clock(std::shared_ptr<Clock const> const& referenceClock);
    std::shared_ptr<Clock const> reference_clock() const;

    [[nodiscard]] std::expected<String, StarException> ambient_noise() const;
    [[nodiscard]] std::expected<List<std::shared_ptr<AudioInstance>>, StarException> pull_sounds();

    // How close is the atmosphere to space?
    float space_level() const;

    bool is_day_time() const;

    // Ranges from 0.0 to 1.0  Blended periodic curve with a period of
    // clock.dayLength, and the blend region size is determined by
    // the variant asset "dayTransitionTime"
    float day_level() const;

    // Returns a value that cycles through the range [0.0, 4.0).  0.0 / 4.0 is
    // mid-morning, 1.0 is mid-day, 2.0 is mid-evening, and 3.0 is mid-night.
    // Does not cycle through evenly, the value will "stick" to mid-day and
    // mid-night based on the value of the variant asset "dayTransitionTime"
    float day_cycle() const;

    float sky_alpha() const;

    Color environment_light() const;
    Color main_sky_color() const;

    Color sky_flash_color() const;

    bool flying() const;
    FlyingType flying_type() const;
    float warp_progress() const;
    WarpPhase warp_phase() const;
    bool in_hyperspace() const;

    // Sample motion and visual fades without advancing the simulation clock,
    // changing gameplay light queries or triggering flight events.
    [[nodiscard]] SkyRenderData render_data(float interpolation) const;
    void reset_presentation();
private:
    static constexpr float DEFAULT_DAY_LENGTH = 1000.0f;
    [[nodiscard]] static std::expected<std::shared_ptr<Sky>, StarException>
    create_with_parameters_(Root& root, SkyParameters parameters, SkyType type);

    [[nodiscard]] std::expected<void, StarException> write_net_states_();
    [[nodiscard]] std::expected<void, StarException> read_net_states_(bool parametersUpdated);

    struct WireState {
        std::int64_t type;
        double time;
        std::uint64_t flyingType;
        bool enterHyperspace;
        bool startInWarp;
        Vec2F worldMoveOffset;
        Vec2F starMoveOffset;
        std::int64_t warpPhase;
        float flyingTimer;
    };
    WireState wire_state_() const;
    void set_wire_state_(WireState const& state);

    void apply_flight_transitions_(bool local);
    void enter_hyperspace_();
    void exit_hyperspace_();

    float space_level_(float altitude) const;
    float sky_alpha_(float altitude) const;
    Color sky_flash_color_(double timer) const;
    Vec2F get_star_offset_() const;
    float get_star_rotation_() const;
    Vec2F get_world_offset_() const;
    float get_world_rotation_() const;
    float speedup_time_() const;
    float slowdown_time_() const;

    struct NumericSettings {
        float flyMaxVelocity;
        float starVelocityFactor;
        float correctionPower;
        float flyingTimer;
        std::optional<float> enterHyperspaceAudioLeadIn;
        std::optional<float> exitHyperspaceAudioLeadIn;
        float dayTransitionTime;
        float skyLevelExponent;
        float flashTimer;
        float hyperspaceSpeedupTime;
        float speedupTime;
        float hyperspaceSlowdownTime;
        float slowdownTime;
    };

    struct PathPose {
        Vec2F offset;
        float rotation;
    };
    struct PathKeyframe {
        float endTime;
        PathPose pose;
    };
    struct FlightPath {
        PathPose origin;
        std::vector<PathKeyframe> keyframes;

        // Returns false after the last frame, applying any terminal jump.
        bool sample(float time, PathPose& pose) const;
    };
    struct FlightPaths {
        std::optional<FlightPath> disembark;
        std::optional<FlightPath> arrival;
    };
    struct PreparedSky {
        std::shared_ptr<SkyRenderDefinition const> definition;
        NumericSettings numericSettings;
        FlightPaths paths;
    };

    [[nodiscard]] std::expected<PreparedSky, StarException>
    prepare_sky_(SkyParameters parameters) const;
    [[nodiscard]] static std::expected<void, StarException>
    prepare_flight_path_(SkyRenderDefinition const& definition, NumericSettings const& numeric,
                         FlightPaths& paths, FlyingType flyingType, WarpPhase warpPhase);
    void activate_sky_(PreparedSky&& prepared);

    Root& root_;
    std::shared_ptr<SkyRenderDefinition const> definition_;
    NumericSettings numericSettings_{};
    FlightPaths flightPaths_;
    bool skyParametersUpdated_ = false;

    SkyType skyType_ = SkyType::Orbital;

    double time_ = 0.0;

    struct PresentationMotion {
        double time;
        double flashTimer;
        float altitude;
        float currentAltitude;
        Vec2F starOffset;
        float starRotation;
        Vec2F worldOffset;
        float worldRotation;
    };
    std::optional<PresentationMotion> previousMotion_;

    std::shared_ptr<Clock const> referenceClock_;
    std::optional<double> clockTrackingTime_;

    float altitude_ = 0.0f;

    FlyingType flyingType_ = FlyingType::None;
    FlyingType lastFlyingType_ = FlyingType::None;
    double flyingTimer_ = 0.0;

    bool enterHyperspace_ = false;
    bool startInWarp_ = false;

    WarpPhase warpPhase_ = WarpPhase::Maintain;
    WarpPhase lastWarpPhase_ = WarpPhase::Maintain;

    double flashTimer_ = 0.0;

    // The star and world offsets and rotations must be different for two
    // reasons: #1, the stars rotate over time, meaning that if they're not
    // different then the world will fly off in a random direction when we leave
    // #2, the stars move at a different, slower rate, controlled by JSON
    // "starVelocityFactor", because they're farther away
    Vec2F starOffset_;
    double starRotation_ = 0.0;
    Vec2F starMoveOffset_;

    Vec2F worldOffset_;
    float worldRotation_ = 0.0f;
    Vec2F worldMoveOffset_;

    // Finally, these are the offsets for the disembark and arrival paths they
    // are applied to BOTH world and star offsets governed by the
    // starVelocityFactor in the latter case

    Vec2F pathOffset_;
    float pathRotation_ = 0.0f;

    bool sentSfx_ = false;

    std::optional<PreparedSky> destWorld_;

    bool netInit_ = false;
    NetElementTop<NetElementGroup> netGroup_;

    NetElementBytes skyParametersNetState_;
    NetElementInt skyTypeNetState_;
    NetElementDouble timeNetState_;
    NetElementUInt flyingTypeNetState_;
    NetElementBool enterHyperspaceNetState_;
    NetElementBool startInWarpNetState_;
    NetElementInt warpPhaseNetState_;
    NetElementData<Vec2F> worldMoveNetState_;
    NetElementData<Vec2F> starMoveNetState_;
    NetElementFloat flyingTimerNetState_;
};

}  // namespace Star

export module star.sky;

export namespace Star {
using ::Star::Clock;
using ::Star::AudioInstance;
using ::Star::Sky;
}  // namespace Star
