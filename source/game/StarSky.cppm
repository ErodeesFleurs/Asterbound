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
    create(Root& root, SkyParameters const& sky_parameters, bool in_orbit);

    // Controls the space sky "flight" system
    [[nodiscard]] std::expected<void, StarException>
    start_flying(bool enter_hyperspace, bool start_in_warp, Json settings = {});
    // Stops flying animation copying the new pertinant sky data from the given
    // sky, as though the sky as moved to a new world.
    [[nodiscard]] std::expected<void, StarException>
    stop_flying_at(std::optional<SkyParameters> destination);

    [[nodiscard]] std::expected<void, StarException> jump_to(SkyParameters parameters);

    [[nodiscard]] std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
    write_update(std::uint64_t from_version = 0, NetCompatibilityRules rules = {});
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
    void set_epoch_time(double epoch_time);

    // Altitude is used to determine, in Atmospheric skies, the percentage of the
    // atmosphere to draw and how much like space it should appear.
    float altitude() const;
    void set_altitude(float altitude);

    // If a reference clock is set, then the epoch time is driven by the
    // reference clock rather than an internal timer
    void set_reference_clock(std::shared_ptr<Clock const> const& reference_clock);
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

    // Samples continuous motion only; simulation clocks, lighting and flight events
    // remain tick-owned.
    [[nodiscard]] SkyRenderData render_data(float interpolation) const;
    void reset_presentation();
private:
    static constexpr float default_day_length = 1000.0f;
    [[nodiscard]] static std::expected<std::shared_ptr<Sky>, StarException>
    create_with_parameters(Root& root, SkyParameters parameters, SkyType type);

    [[nodiscard]] std::expected<void, StarException> write_net_states();
    [[nodiscard]] std::expected<void, StarException> read_net_states(bool parameters_updated);

    struct WireState {
        std::int64_t type;
        double time;
        std::uint64_t flying_type;
        bool enter_hyperspace;
        bool start_in_warp;
        Vec2F world_move_offset;
        Vec2F star_move_offset;
        std::int64_t warp_phase;
        float flying_timer;
    };
    WireState wire_state() const;
    void set_wire_state(WireState const& state);

    void apply_flight_transitions(bool local);
    void enter_hyperspace();
    void exit_hyperspace();

    Vec2F get_star_offset() const;
    float get_star_rotation() const;
    Vec2F get_world_offset() const;
    float get_world_rotation() const;
    float speedup_time() const;
    float slowdown_time() const;

    struct NumericSettings {
        float fly_max_velocity;
        float star_velocity_factor;
        float correction_power;
        float flying_timer;
        std::optional<float> enter_hyperspace_audio_lead_in;
        std::optional<float> exit_hyperspace_audio_lead_in;
        float day_transition_time;
        float sky_level_exponent;
        float flash_timer;
        float hyperspace_speedup_time;
        float speedup_time;
        float hyperspace_slowdown_time;
        float slowdown_time;
    };

    struct PathPose {
        Vec2F offset;
        float rotation;
    };
    struct PathKeyframe {
        float end_time;
        PathPose pose;
    };
    struct FlightPath {
        PathPose origin;
        std::vector<PathKeyframe> keyframes;

        // No pose means that the phase has ended; keep the last sampled pose.
        std::optional<PathPose> sample(float time) const;
    };
    struct FlightPaths {
        std::optional<FlightPath> disembark;
        std::optional<FlightPath> arrival;
    };
    struct PreparedSky {
        std::shared_ptr<SkyRenderDefinition const> definition;
        NumericSettings numeric_settings;
        FlightPaths paths;
    };

    [[nodiscard]] std::expected<PreparedSky, StarException>
    prepare_sky(SkyParameters parameters) const;
    [[nodiscard]] static std::expected<void, StarException>
    prepare_flight_path(SkyRenderDefinition const& definition, NumericSettings const& numeric,
                        FlightPaths& paths, FlyingType flying_type, WarpPhase warp_phase);
    void activate_sky(PreparedSky&& prepared);

    Root& m_root;
    std::shared_ptr<SkyRenderDefinition const> m_definition;
    NumericSettings m_numeric_settings{};
    FlightPaths m_flight_paths;
    bool m_sky_parameters_updated = false;

    SkyType m_sky_type = SkyType::Orbital;

    double m_time = 0.0;

    struct PresentationMotion {
        double time;
        Vec2F star_offset;
        float star_rotation;
        Vec2F world_offset;
        float world_rotation;
    };
    std::optional<PresentationMotion> m_previous_motion;

    std::shared_ptr<Clock const> m_reference_clock;
    std::optional<double> m_clock_tracking_time;

    float m_altitude = 0.0f;

    FlyingType m_flying_type = FlyingType::None;
    FlyingType m_last_flying_type = FlyingType::None;
    double m_flying_timer = 0.0;

    bool m_enter_hyperspace = false;
    bool m_start_in_warp = false;

    WarpPhase m_warp_phase = WarpPhase::Maintain;
    WarpPhase m_last_warp_phase = WarpPhase::Maintain;

    double m_flash_timer = 0.0;

    // The star and world offsets and rotations must be different for two
    // reasons: #1, the stars rotate over time, meaning that if they're not
    // different then the world will fly off in a random direction when we leave
    // #2, the stars move at a different, slower rate, controlled by JSON
    // "starVelocityFactor", because they're farther away
    Vec2F m_star_offset;
    double m_star_rotation = 0.0;
    Vec2F m_star_move_offset;

    Vec2F m_world_offset;
    float m_world_rotation = 0.0f;
    Vec2F m_world_move_offset;

    // Finally, these are the offsets for the disembark and arrival paths they
    // are applied to BOTH world and star offsets governed by the
    // starVelocityFactor in the latter case

    Vec2F m_path_offset;
    float m_path_rotation = 0.0f;

    bool m_sent_sfx = false;

    std::optional<PreparedSky> m_dest_world;

    bool m_net_init = false;
    NetElementTop<NetElementGroup> m_net_group;

    NetElementBytes m_sky_parameters_net_state;
    NetElementInt m_sky_type_net_state;
    NetElementDouble m_time_net_state;
    NetElementUInt m_flying_type_net_state;
    NetElementBool m_enter_hyperspace_net_state;
    NetElementBool m_start_in_warp_net_state;
    NetElementInt m_warp_phase_net_state;
    NetElementData<Vec2F> m_world_move_net_state;
    NetElementData<Vec2F> m_star_move_net_state;
    NetElementFloat m_flying_timer_net_state;
};

}  // namespace Star

export module star.sky;

export namespace Star {
using ::Star::Clock;
using ::Star::AudioInstance;
using ::Star::Sky;
}  // namespace Star
