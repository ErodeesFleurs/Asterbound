import star.format;
import star.json;
import star.json_extra;
import star.interpolation;
import star.ordered_map;
import star.either;
import star.vector;
import star.game_types;
import star.color;
import star.bi_map;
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
import star.data_stream_extra;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.string;
import star.time;
import star.random_point;
import star.audio;
import star.map;
import star.set;

import star.celestial_coordinate;
import star.sky_types;
import star.animation;
import star.particle;
import star.weather_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.celestial_types;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.celestial_graphics;
import star.mixer;
import star.sky_parameters;
import star.sky_render_data;

import star.sky;

import star.compression;
import star.celestial_database;

import star.data_stream_devices;

import star.net_compatibility;
import star.byte_array;
import star.array;
import star.math_common;
import star.algorithm;
import star.net_element;

namespace Star {

Sky::Sky(InitializeTag, Root& root) : m_root(root) {}

std::expected<std::shared_ptr<Sky>, StarException> Sky::create(Root& root) {
    return create_with_parameters(root, SkyParameters{}, SkyType::Orbital);
}

std::expected<std::shared_ptr<Sky>, StarException>
Sky::create(Root& root, SkyParameters const& parameters, bool in_orbit) {
    return create_with_parameters(root, parameters,
                                  in_orbit ? SkyType::Orbital : parameters.sky_type);
}

std::expected<std::shared_ptr<Sky>, StarException>
Sky::create_with_parameters(Root& root, SkyParameters parameters, SkyType type) {
    auto sky = std::make_shared<Sky>(InitializeTag{}, root);
    auto prepared = sky->prepare_sky(std::move(parameters));
    if (!prepared)
        return std::unexpected(std::move(prepared.error()));

    // This order is the legacy wire field order, not declaration order.
    std::array<std::reference_wrapper<NetElement>, 10> fields{sky->m_sky_parameters_net_state,
                                                              sky->m_sky_type_net_state,
                                                              sky->m_time_net_state,
                                                              sky->m_flying_type_net_state,
                                                              sky->m_enter_hyperspace_net_state,
                                                              sky->m_start_in_warp_net_state,
                                                              sky->m_world_move_net_state,
                                                              sky->m_star_move_net_state,
                                                              sky->m_warp_phase_net_state,
                                                              sky->m_flying_timer_net_state};
    for (NetElement& field : fields) {
        if (auto result = sky->m_net_group.add_net_element(field); !result)
            return std::unexpected(std::move(result.error()));
    }
    sky->activate_sky(std::move(*prepared));
    sky->m_sky_type = type;
    return sky;
}

std::expected<void, StarException> Sky::start_flying(bool enter_hyperspace, bool start_in_warp,
                                                     Json settings) {
    auto flying_type = start_in_warp ? FlyingType::Warp : FlyingType::Disembarking;
    auto phase = flying_type == m_last_flying_type ? m_warp_phase : WarpPhase::SpeedingUp;
    if (settings.is_type(Json::Type::Object)) {
        auto parameters = m_definition->parameters;
        parameters.settings = std::move(settings);
        auto prepared = prepare_sky(std::move(parameters));
        if (!prepared)
            return std::unexpected(std::move(prepared.error()));
        if (auto path = prepare_flight_path(*prepared->definition, prepared->numeric_settings,
                                            prepared->paths, flying_type, phase);
            !path)
            return std::unexpected(std::move(path.error()));
        activate_sky(std::move(*prepared));
    } else {
        if (auto path = prepare_flight_path(*m_definition, m_numeric_settings, m_flight_paths,
                                            flying_type, phase);
            !path)
            return std::unexpected(std::move(path.error()));
        reset_presentation();
    }
    m_flying_type = flying_type;
    m_flying_timer = 0;
    m_enter_hyperspace = enter_hyperspace;
    m_start_in_warp = start_in_warp;
    return {};
}

std::expected<void, StarException> Sky::stop_flying_at(std::optional<SkyParameters> destination) {
    if (!destination) {
        m_dest_world.reset();
        return {};
    }
    auto prepared = prepare_sky(std::move(*destination));
    if (!prepared)
        return std::unexpected(std::move(prepared.error()));
    if (auto path =
            prepare_flight_path(*prepared->definition, prepared->numeric_settings, prepared->paths,
                                FlyingType::Arriving, WarpPhase::SlowingDown);
        !path)
        return std::unexpected(std::move(path.error()));
    m_dest_world = std::move(*prepared);
    return {};
}

std::expected<void, StarException> Sky::jump_to(SkyParameters parameters) {
    auto prepared = prepare_sky(std::move(parameters));
    if (!prepared)
        return std::unexpected(std::move(prepared.error()));
    if (auto path = prepare_flight_path(*prepared->definition, prepared->numeric_settings,
                                        prepared->paths, m_flying_type, m_warp_phase);
        !path)
        return std::unexpected(std::move(path.error()));
    activate_sky(std::move(*prepared));
    return {};
}

std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
Sky::write_update(std::uint64_t from_version, NetCompatibilityRules rules) {
    if (auto stored = write_net_states(); !stored)
        return std::unexpected(std::move(stored.error()));
    return m_net_group.write_net_state(from_version, rules);
}

std::expected<void, StarException> Sky::read_update(ByteArray const& data,
                                                    NetCompatibilityRules rules) {
    if (data.empty())
        return {};

    auto previous = wire_state();
    auto decoded = m_net_group.read_net_state(data, 0.0f, rules);
    bool const parameters_updated = m_sky_parameters_net_state.pull_updated();
    if (decoded)
        decoded = read_net_states(parameters_updated);
    if (!decoded) {
        // The group mutates fields as it goes, even if a later field or Sky preparation
        // fails. A later sparse delta must start from the last accepted scalar fields.
        set_wire_state(previous);
        // Parameters only participate when received in this packet; discard the
        // update flag above and regenerate the accepted payload if we ever publish.
        m_sky_parameters_updated |= parameters_updated;
    }
    return decoded;
}

void Sky::state_update() {
    apply_flight_transitions(true);
}

void Sky::apply_flight_transitions(bool local) {
    bool const changed_type = m_last_flying_type != m_flying_type;
    if (changed_type || m_last_warp_phase != m_warp_phase)
        reset_presentation();
    if (changed_type) {
        m_flying_timer = 0;
        if (m_flying_type == FlyingType::Warp) {
            if (local) {
                m_warp_phase = WarpPhase::SpeedingUp;
                if (m_start_in_warp) {
                    if (m_enter_hyperspace)
                        m_warp_phase = WarpPhase::Maintain;
                    else
                        m_flying_timer = speedup_time();
                    m_last_warp_phase = m_warp_phase;
                }
            }

            float max_velocity = m_numeric_settings.fly_max_velocity;
            m_world_move_offset =
                Vec2F::with_angle(m_path_rotation, max_velocity / 2.0 * speedup_time());
            m_star_move_offset =
                Vec2F::with_angle(0, (max_velocity * m_numeric_settings.star_velocity_factor) /
                                         2.0 * speedup_time());
        } else if (m_flying_type == FlyingType::Arriving) {
            m_sent_sfx = false;
            m_world_offset = {};
            m_star_offset = {};
        }
    }

    if (m_flying_type == FlyingType::Warp &&
        (m_last_warp_phase != m_warp_phase ||
         (!local && changed_type && m_warp_phase == WarpPhase::SlowingDown))) {
        m_flying_timer = 0;
        if (m_warp_phase == WarpPhase::SpeedingUp)
            m_sent_sfx = false;
        else if (m_warp_phase == WarpPhase::Maintain)
            enter_hyperspace();
        else if (m_warp_phase == WarpPhase::SlowingDown)
            exit_hyperspace();
    }
    m_last_flying_type = m_flying_type;
    m_last_warp_phase = m_warp_phase;
}

std::expected<void, StarException> Sky::update(double dt) {
    auto const time = m_reference_clock ? m_reference_clock->time() : m_time + dt;
    // The first tick uses its caller's duration; later ones follow clock corrections.
    if (m_reference_clock && m_clock_tracking_time)
        dt = time - *m_clock_tracking_time;
    auto const flash_timer = std::max(0.0, m_flash_timer - dt);
    if (classify_finite(time, dt, flash_timer) != std::array{true, true, true})
        return std::unexpected(SkyException("Sky clock or update duration is out of range"));
    auto next_type = m_flying_type;
    auto next_phase = m_warp_phase;
    bool arrive_at_destination = false;
    double flying_timer = m_flying_timer;
    auto star_offset = m_star_offset;
    auto world_offset = m_world_offset;
    PathPose pose{m_path_offset, m_path_rotation};
    if (flying()) {
        flying_timer += dt;
        if (!is_finite(flying_timer) || std::abs(flying_timer) > std::numeric_limits<float>::max())
            return std::unexpected(SkyException("Sky flight timer is out of range"));

        if (m_flying_type == FlyingType::Disembarking) {
            if (auto sample = m_flight_paths.disembark->sample(flying_timer))
                pose = *sample;
            else
                next_type = FlyingType::Warp;
        } else if (m_flying_type == FlyingType::Arriving) {
            if (auto sample = m_flight_paths.arrival->sample(flying_timer))
                pose = *sample;
            else
                next_type = FlyingType::None;

            star_offset -= star_offset * m_numeric_settings.correction_power;
            world_offset -= world_offset * m_numeric_settings.correction_power;
        } else {
            float const direction = m_warp_phase == WarpPhase::SlowingDown ? -1.0f : 1.0f;
            float fraction = 1.0f;
            if (m_warp_phase == WarpPhase::SpeedingUp)
                fraction = flying_timer / speedup_time();
            else if (m_warp_phase == WarpPhase::SlowingDown)
                fraction = 1 - flying_timer / slowdown_time();

            if (std::abs(fraction) < 1.0f) {
                float const percentage = fraction * fraction;
                star_offset =
                    (direction * m_star_move_offset * percentage).rotate(-get_star_rotation());
                world_offset =
                    (direction * m_world_move_offset * percentage).rotate(-get_world_rotation());
            } else {
                double const distance = m_numeric_settings.fly_max_velocity * dt *
                                        m_numeric_settings.star_velocity_factor;
                if (!is_finite(distance) || std::abs(distance) > std::numeric_limits<float>::max())
                    return std::unexpected(SkyException("Sky flight movement is out of range"));
                star_offset += Vec2F::with_angle(-get_star_rotation(), distance);
                world_offset = m_world_move_offset;
            }

            if (m_warp_phase == WarpPhase::SpeedingUp && flying_timer >= speedup_time()) {
                if (m_enter_hyperspace)
                    next_phase = WarpPhase::Maintain;
                else
                    arrive_at_destination = m_dest_world.has_value();
            } else if (m_warp_phase == WarpPhase::Maintain &&
                       flying_timer >= m_numeric_settings.flying_timer) {
                arrive_at_destination = m_dest_world.has_value();
            } else if (m_warp_phase == WarpPhase::SlowingDown && flying_timer >= slowdown_time()) {
                next_type = FlyingType::Arriving;
            }
        }
        if (classify_finite(star_offset[0] + pose.offset[0], star_offset[1] + pose.offset[1],
                            world_offset[0] + pose.offset[0], world_offset[1] + pose.offset[1],
                            pose.rotation) != std::array{true, true, true, true, true})
            return std::unexpected(SkyException("Sky flight pose is out of range"));
    } else {
        star_offset = {};
        world_offset = {};
        pose = {};
    }

    double star_rotation = 0;
    if (next_type == FlyingType::None) {
        double const day_length = this->day_length();
        // Keep ordinary tick arithmetic unchanged. Reduce exceptionally large jumps
        // before multiplying so even extreme finite clock corrections cannot overflow.
        double const rotation_dt =
            std::abs(dt) <= std::numeric_limits<float>::max() ? dt : std::fmod(dt, day_length);
        star_rotation =
            normalize_angle(m_star_rotation + rotation_dt / day_length * 2 * std::numbers::pi);
    }

    m_time = time;
    if (m_reference_clock)
        m_clock_tracking_time = time;
    m_flash_timer = flash_timer;
    m_flying_timer = flying_timer;
    m_star_offset = star_offset;
    m_world_offset = world_offset;
    m_path_offset = pose.offset;
    m_path_rotation = pose.rotation;
    if (!flying())
        m_world_rotation = 0;
    m_flying_type = next_type;
    m_warp_phase = next_phase;
    if (arrive_at_destination) {
        activate_sky(std::move(*m_dest_world));
        m_dest_world.reset();
        m_warp_phase = WarpPhase::SlowingDown;
    }
    apply_flight_transitions(true);
    m_star_rotation = star_rotation;
    return {};
}

void Sky::set_type(SkyType sky_type) {
    if (m_sky_type != sky_type)
        reset_presentation();
    m_sky_type = sky_type;
}

SkyType Sky::type() const {
    return m_sky_type;
}

bool Sky::in_space() const {
    return m_sky_type == SkyType::Orbital || m_sky_type == SkyType::Warp ||
           m_sky_type == SkyType::Space;
}

std::uint64_t Sky::seed() const {
    return m_definition->parameters.seed;
}

float Sky::day_length() const {
    return m_definition->parameters.day_length.value_or(default_day_length);
}

std::uint32_t Sky::day() const {
    if (!m_definition->parameters.day_length)
        return 0;
    return static_cast<std::uint32_t>(
        std::clamp(std::floor(epoch_time() / day_length()), 0.0,
                   double(std::numeric_limits<std::uint32_t>::max())));
}

float Sky::time_of_day() const {
    if (!m_definition->parameters.day_length)
        return 0;
    return std::fmod(epoch_time(), static_cast<double>(day_length()));
}

double Sky::epoch_time() const {
    return m_time;
}

void Sky::set_epoch_time(double epoch_time) {
    if (!is_finite(epoch_time))
        return;
    reset_presentation();
    m_time = epoch_time;
}

float Sky::altitude() const {
    return m_altitude;
}

void Sky::set_altitude(float altitude) {
    if (is_finite(altitude))
        m_altitude = altitude;
}

void Sky::set_reference_clock(std::shared_ptr<Clock const> const& reference_clock) {
    reset_presentation();
    m_reference_clock = reference_clock;
    if (m_reference_clock)
        m_time = m_reference_clock->time();
    m_clock_tracking_time.reset();
}

std::shared_ptr<Clock const> Sky::reference_clock() const {
    return m_reference_clock;
}

std::expected<String, StarException> Sky::ambient_noise() const {
    if (flying()) {
        if (m_flying_type == FlyingType::Warp && m_warp_phase == WarpPhase::Maintain) {
            return m_definition->settings.query_string("hyperspaceAudio");
        } else {
            return m_definition->settings.query_string("engineAudio");
        }
    }

    return "";
}

std::expected<List<std::shared_ptr<AudioInstance>>, StarException> Sky::pull_sounds() {
    List<std::shared_ptr<AudioInstance>> res;
    if (m_sent_sfx)
        return res;

    std::string_view cue;
    if (m_flying_type == FlyingType::Warp) {
        std::optional<float> trigger;
        if (m_warp_phase == WarpPhase::SpeedingUp) {
            cue = "enterHyperspaceAudio";
            if (m_enter_hyperspace && m_numeric_settings.enter_hyperspace_audio_lead_in)
                trigger = speedup_time() - *m_numeric_settings.enter_hyperspace_audio_lead_in;
        } else if (m_warp_phase == WarpPhase::Maintain) {
            cue = "exitHyperspaceAudio";
            if (m_numeric_settings.exit_hyperspace_audio_lead_in)
                trigger = m_numeric_settings.flying_timer -
                          *m_numeric_settings.exit_hyperspace_audio_lead_in;
        } else {
            return res;
        }
        if (!trigger || !is_finite(*trigger) || *trigger < 0) {
            m_sent_sfx = true;
            return res;
        }
        if (m_flying_timer < *trigger)
            return res;
    } else if (m_flying_type == FlyingType::Arriving) {
        cue = "arrivalAudio";
    } else {
        return res;
    }

    m_sent_sfx = true;
    auto assets = m_root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto instance = m_definition->settings.get_string(String(cue))
                        .and_then([&](String const& path) { return (*assets)->audio(path); })
                        .and_then([](std::shared_ptr<Audio const> const& audio) {
                            return AudioInstance::create(*audio);
                        });
    if (instance)
        res.push_back(std::move(*instance));
    else if (auto logged =
                 m_root.logger().warn("Skipping sky cue '{}': {}", cue, instance.error().what());
             !logged)
        return std::unexpected(std::move(logged.error()));
    return res;
}

float Sky::space_level() const {
    auto const& parameters = m_definition->parameters;
    if (type() == SkyType::Atmospheric && parameters.space_level && parameters.surface_level) {
        auto const space = *parameters.space_level;
        auto const surface = *parameters.surface_level;
        if (m_altitude <= surface)
            return 0.0f;
        if (m_altitude >= space)
            return 1.0f;
        return (m_altitude - surface) / (space - surface);
    }
    return 1.0f;
}

namespace {

bool in_orbit_or_warp(SkyType type) {
    return type == SkyType::Orbital || type == SkyType::Warp;
}

float sample_orbit_angle(float time_of_day, float day_length) {
    return 2 * std::numbers::pi * time_of_day / day_length;
}

float sample_day_level(float cycle) {
    // Blend evenly between 0.0 at midnight and 1.0 at midday and back.
    if (cycle < 1.0)
        return cycle / 2 + 0.5f;
    if (cycle > 3.0)
        return (cycle - 3) / 2;
    return 1.0 - (cycle - 1.0) / 2;
}

float sample_day_cycle(float transition_duration, float day_length, float time_of_day) {
    float const transition_time = transition_duration / 2;
    // Time of day starts at mid-dawn; shift to the beginning of morning.
    float const shifted_time = positive_mod(time_of_day + transition_time / 2, day_length);

    // Beginning/end of morning, beginning/end of evening, then next morning.
    Array<float, 5> const transition_positions = {0.0f, transition_time, day_length / 2,
                                                  day_length / 2 + transition_time, day_length};
    constexpr Array<float, 5> transition_values = {-1.0f, 1.0f, 1.0f, 3.0f, 3.0f};
    return positive_mod(parametric_interpolate2(transition_positions, transition_values,
                                                shifted_time, SinWeightOperator<float>(),
                                                BoundMode::Clamp),
                        4.0f);
}

struct SkyColorBlend {
    std::size_t first;
    std::size_t second;
    Array<float, 2> weights;

    Color mix(Color const& low, Color const& high) const {
        return Color::rgba_f(low.to_rgba_f() * weights[0] + high.to_rgba_f() * weights[1]);
    }
};

SkyColorBlend sample_color_blend(float cycle) {
    auto const bound = get_bound2(cycle, std::size_t{4}, BoundMode::Wrap);
    return {bound.i0, bound.i1, SinWeightOperator<float>()(bound.offset)};
}

Color sample_environment_light(SkyColoring const& coloring, SkyColorBlend const& blend) {
    std::array const colors = {std::cref(coloring.morning_light_color),
                               std::cref(coloring.day_light_color),
                               std::cref(coloring.evening_light_color),
                               std::cref(coloring.night_light_color)};
    return blend.mix(colors[blend.first].get(), colors[blend.second].get());
}

std::pair<Color, Color> sample_sky_rect_colors(SkyColoring const& coloring,
                                               SkyColorBlend const& blend, float alpha) {
    std::array const colors = {std::cref(coloring.morning_colors), std::cref(coloring.day_colors),
                               std::cref(coloring.evening_colors),
                               std::cref(coloring.night_colors)};
    auto const& low = colors[blend.first].get();
    auto const& high = colors[blend.second].get();
    auto top = blend.mix(low.first, high.first);
    auto bottom = blend.mix(low.second, high.second);
    top.set_alpha(top.alpha() * alpha);
    bottom.set_alpha(bottom.alpha() * alpha);
    return {top, bottom};
}

}  // namespace

bool Sky::is_day_time() const {
    return day_level() >= 0.5;
}

float Sky::day_level() const {
    return sample_day_level(day_cycle());
}

float Sky::day_cycle() const {
    // Always middle of the night in orbit or warp space.
    if (in_orbit_or_warp(type()))
        return 3.0f;
    return sample_day_cycle(m_numeric_settings.day_transition_time, day_length(), time_of_day());
}

float Sky::sky_alpha() const {
    if (m_sky_type != SkyType::Atmospheric)
        return 0.0f;
    float const sky_level = 1.0f - space_level();
    return std::clamp(std::pow(sky_level, m_numeric_settings.sky_level_exponent), 0.0f, 1.0f);
}

Color Sky::environment_light() const {
    if (in_orbit_or_warp(m_sky_type))
        return Color::PALETTE_BLACK;
    auto const& coloring = m_definition->parameters.sky_coloring;
    if (auto value = coloring.maybe_left_ref())
        return sample_environment_light(value->get(), sample_color_blend(day_cycle()));
    return coloring.right_ref();
}

Color Sky::main_sky_color() const {
    if (auto coloring = m_definition->parameters.sky_coloring.maybe_left_ref())
        return coloring->get().main_color;

    return Color::PALETTE_BLACK;
}

Color Sky::sky_flash_color() const {
    Color res = Color::PALETTE_WHITE;
    float duration = m_numeric_settings.flash_timer;
    res.set_alpha_f(duration == 0.0f ? 0.0 : std::clamp(m_flash_timer / duration, 0.0, 1.0));
    return res;
}

bool Sky::flying() const {
    return m_flying_type != FlyingType::None;
}

FlyingType Sky::flying_type() const {
    return m_flying_type;
}

float Sky::warp_progress() const {
    if (m_flying_type == FlyingType::Warp) {
        auto warp_time = speedup_time() + m_numeric_settings.flying_timer + slowdown_time();
        auto timer = m_flying_timer;
        if (m_warp_phase < WarpPhase::SpeedingUp)
            timer += speedup_time();
        if (m_warp_phase < WarpPhase::Maintain)
            timer += m_numeric_settings.flying_timer;
        constexpr double max_progress = std::numeric_limits<float>::max();
        return std::clamp(timer / warp_time, -max_progress, max_progress);
    }
    return 0.0;
}

WarpPhase Sky::warp_phase() const {
    return m_warp_phase;
}

bool Sky::in_hyperspace() const {
    return m_flying_type == FlyingType::Warp && m_enter_hyperspace;
}

SkyRenderData Sky::render_data(float interpolation) const {
    SkyRenderData sample;
    sample.definition = m_definition;
    sample.type = m_sky_type;
    sample.sky_alpha = sky_alpha();
    sample.day_length = day_length();
    sample.time_of_day = time_of_day();
    sample.epoch_time = epoch_time();
    sample.star_offset = get_star_offset();
    sample.star_rotation = get_star_rotation();
    sample.world_offset = get_world_offset();
    sample.world_rotation = get_world_rotation();

    // Lighting belongs to the logic tick even when the visible motion is sampled
    // between ticks below.
    bool const unlit = in_orbit_or_warp(sample.type);
    float const cycle = unlit ? 3.0f
                              : sample_day_cycle(m_numeric_settings.day_transition_time,
                                                 sample.day_length, sample.time_of_day);
    sample.day_level = sample_day_level(cycle);
    auto const& parameters = sample.definition->parameters;
    if (auto value = parameters.sky_coloring.maybe_left_ref()) {
        auto const& coloring = value->get();
        auto const blend = sample_color_blend(cycle);
        sample.environment_light =
            unlit ? Color::PALETTE_BLACK : sample_environment_light(coloring, blend);
        sample.main_sky_color = coloring.main_color;
        std::tie(sample.top_rect_color, sample.bottom_rect_color) =
            sample_sky_rect_colors(coloring, blend, sample.sky_alpha);
    } else {
        sample.environment_light =
            unlit ? Color::PALETTE_BLACK : parameters.sky_coloring.right_ref();
        sample.main_sky_color = Color::PALETTE_BLACK;
        sample.top_rect_color = Color::PALETTE_CLEAR;
        sample.bottom_rect_color = Color::PALETTE_CLEAR;
    }
    sample.flash_color = sky_flash_color();

    if (m_previous_motion && interpolation < 1.0f) {
        float const alpha = std::clamp(interpolation, 0.0f, 1.0f);
        auto const& previous = *m_previous_motion;
        sample.epoch_time = std::lerp(previous.time, sample.epoch_time, static_cast<double>(alpha));
        sample.time_of_day =
            parameters.day_length
                ? std::fmod(sample.epoch_time, static_cast<double>(sample.day_length))
                : 0.0f;
        sample.star_offset = lerp(alpha, previous.star_offset, sample.star_offset);
        sample.star_rotation = angle_lerp(alpha, previous.star_rotation, sample.star_rotation);
        sample.world_offset = lerp(alpha, previous.world_offset, sample.world_offset);
        sample.world_rotation = angle_lerp(alpha, previous.world_rotation, sample.world_rotation);
    }
    sample.orbit_angle = sample_orbit_angle(sample.time_of_day, sample.day_length);
    return sample;
}

void Sky::reset_presentation() {
    m_previous_motion.reset();
}

void Sky::begin_update() {
    m_previous_motion = PresentationMotion{m_time, get_star_offset(), get_star_rotation(),
                                           get_world_offset(), get_world_rotation()};
}

Sky::WireState Sky::wire_state() const {
    return {m_sky_type_net_state.get(),      m_time_net_state.get(),
            m_flying_type_net_state.get(),   m_enter_hyperspace_net_state.get(),
            m_start_in_warp_net_state.get(), m_world_move_net_state.get(),
            m_star_move_net_state.get(),     m_warp_phase_net_state.get(),
            m_flying_timer_net_state.get()};
}

void Sky::set_wire_state(WireState const& state) {
    m_sky_type_net_state.set(state.type);
    m_time_net_state.set(state.time);
    m_flying_type_net_state.set(state.flying_type);
    m_enter_hyperspace_net_state.set(state.enter_hyperspace);
    m_start_in_warp_net_state.set(state.start_in_warp);
    m_world_move_net_state.set(state.world_move_offset);
    m_star_move_net_state.set(state.star_move_offset);
    m_warp_phase_net_state.set(state.warp_phase);
    m_flying_timer_net_state.set(state.flying_timer);
}

std::expected<void, StarException> Sky::write_net_states() {
    if (m_sky_parameters_updated) {
        auto json = m_definition->parameters.to_json();
        if (!json)
            return std::unexpected(std::move(json.error()));
        auto bytes = DataStreamBuffer::serialize<Json>(*json);
        if (!bytes)
            return std::unexpected(std::move(bytes.error()));
        if (m_sky_parameters_net_state.get() != *bytes) {
            m_sky_parameters_net_state.push(std::move(*bytes));
            (void)m_sky_parameters_net_state.pull_updated();
        }
        m_sky_parameters_updated = false;
    }

    set_wire_state({std::to_underlying(m_sky_type), m_time, std::to_underlying(m_flying_type),
                    m_enter_hyperspace, m_start_in_warp, m_world_move_offset, m_star_move_offset,
                    std::to_underlying(m_warp_phase), static_cast<float>(m_flying_timer)});
    return {};
}

std::expected<void, StarException> Sky::read_net_states(bool parameters_updated) {
    auto const state = wire_state();
    if (state.type < std::to_underlying(SkyType::Barren) ||
        state.type > std::to_underlying(SkyType::Space) ||
        state.flying_type > std::to_underlying(FlyingType::Arriving) ||
        state.warp_phase < std::to_underlying(WarpPhase::SlowingDown) ||
        state.warp_phase > std::to_underlying(WarpPhase::SpeedingUp))
        return std::unexpected(SkyException("Invalid sky network type or flight phase"));
    if (classify_finite(state.time, state.flying_timer, state.world_move_offset[0],
                        state.world_move_offset[1], state.star_move_offset[0],
                        state.star_move_offset[1]) !=
        std::array{true, true, true, true, true, true})
        return std::unexpected(SkyException("Non-finite sky network clock or flight movement"));

    auto const flying_type = static_cast<FlyingType>(state.flying_type);
    auto const warp_phase = static_cast<WarpPhase>(state.warp_phase);
    if (parameters_updated) {
        DataStreamReader reader(m_sky_parameters_net_state.get().span());
        auto json = reader.read<Json>();
        if (!json)
            return std::unexpected(std::move(json.error()));
        auto at_end = reader.at_end();
        if (!at_end)
            return std::unexpected(std::move(at_end.error()));
        if (!*at_end)
            return std::unexpected(SkyException("Trailing data in sky network parameters"));
        auto parameters = SkyParameters::create(*json);
        if (!parameters)
            return std::unexpected(std::move(parameters.error()));
        auto prepared = prepare_sky(std::move(*parameters));
        if (!prepared)
            return std::unexpected(std::move(prepared.error()));
        if (auto path = prepare_flight_path(*prepared->definition, prepared->numeric_settings,
                                            prepared->paths, flying_type, warp_phase);
            !path)
            return std::unexpected(std::move(path.error()));
        activate_sky(std::move(*prepared));
        // The received payload already describes the committed parameters.
        m_sky_parameters_updated = false;
    } else {
        if (auto path = prepare_flight_path(*m_definition, m_numeric_settings, m_flight_paths,
                                            flying_type, warp_phase);
            !path)
            return std::unexpected(std::move(path.error()));
        reset_presentation();
    }

    m_time = state.time;
    m_enter_hyperspace = state.enter_hyperspace;
    m_start_in_warp = state.start_in_warp;
    m_flying_type = flying_type;
    m_warp_phase = warp_phase;
    apply_flight_transitions(false);
    m_sky_type = static_cast<SkyType>(state.type);
    if (!m_net_init) {
        m_net_init = true;
        m_flying_timer = state.flying_timer;
        m_world_move_offset = state.world_move_offset;
        m_star_move_offset = state.star_move_offset;
    }
    return {};
}

void Sky::enter_hyperspace() {
    m_flash_timer = m_numeric_settings.flash_timer;
    set_type(SkyType::Warp);
    m_sent_sfx = false;
}

void Sky::exit_hyperspace() {
    auto const& origin = m_flight_paths.arrival->origin;
    m_path_offset = origin.offset;
    m_path_rotation = origin.rotation;
    m_flash_timer = m_numeric_settings.flash_timer;
    set_type(SkyType::Orbital);
    m_sent_sfx = false;

    float const max_velocity = m_numeric_settings.fly_max_velocity;
    float const star_velocity = max_velocity * m_numeric_settings.star_velocity_factor;
    m_world_offset = m_world_move_offset =
        Vec2F::with_angle(0, max_velocity / 2.0 * slowdown_time());
    m_star_offset = m_star_move_offset =
        Vec2F::with_angle(0, star_velocity / 2.0 * slowdown_time());
    m_world_rotation = m_star_rotation = 0;
}

std::expected<void, StarException>
Sky::prepare_flight_path(SkyRenderDefinition const& definition, NumericSettings const& numeric,
                         FlightPaths& paths, FlyingType flying_type, WarpPhase warp_phase) {
    bool const disembark = flying_type == FlyingType::Disembarking;
    bool const arrival = flying_type == FlyingType::Arriving ||
                         (flying_type == FlyingType::Warp && warp_phase == WarpPhase::SlowingDown);
    if (!disembark && !arrival)
        return {};
    auto& cached = disembark ? paths.disembark : paths.arrival;
    if (cached)
        return {};

    auto const& settings = definition.settings;
    auto const space = definition.parameters.sky_type == SkyType::Space;
    auto const origin_key =
        disembark ? (space ? String("spaceDisembarkOrigin") : String("disembarkOrigin"))
                  : (space ? String("spaceArrivalOrigin") : String("arrivalOrigin"));
    auto const path_key = disembark
                              ? (space ? String("spaceDisembarkPath") : String("disembarkPath"))
                              : (space ? String("spaceArrivalPath") : String("arrivalPath"));
    auto parse_pose = [](Json const& value) -> std::expected<PathPose, StarException> {
        auto offset = value.get("offset").and_then(json_to_vec2f);
        if (!offset)
            return std::unexpected(std::move(offset.error()));
        auto rotation = value.get_float("rotation");
        if (!rotation)
            return std::unexpected(std::move(rotation.error()));
        if (classify_finite((*offset)[0], (*offset)[1], *rotation) != std::array{true, true, true})
            return std::unexpected(SkyException("Non-finite sky flight pose"));
        return PathPose{*offset, static_cast<float>(*rotation * constants::DEGREES_TO_RADIANS)};
    };

    auto origin = settings.get(origin_key).and_then(parse_pose);
    if (!origin)
        return std::unexpected(std::move(origin.error()));
    if (arrival) {
        float const world_velocity = numeric.fly_max_velocity;
        float const star_velocity = world_velocity * numeric.star_velocity_factor;
        for (auto duration : {numeric.slowdown_time, numeric.hyperspace_slowdown_time}) {
            float const world_position =
                origin->offset[0] + static_cast<float>(world_velocity / 2.0 * duration);
            float const star_position =
                origin->offset[0] + static_cast<float>(star_velocity / 2.0 * duration);
            if (classify_finite(world_position, star_position) != std::array{true, true})
                return std::unexpected(
                    SkyException("Sky arrival origin and movement exceed the position range"));
        }
    }
    auto path = settings.get(path_key).and_then(&Json::array_ptr);
    if (!path)
        return std::unexpected(std::move(path.error()));
    FlightPath compiled{*origin, {}};
    compiled.keyframes.reserve((*path)->size());
    float end_time = 0;
    for (auto const& entry : **path) {
        auto pose = parse_pose(entry);
        if (!pose)
            return std::unexpected(std::move(pose.error()));
        auto duration = entry.get_float("time");
        if (!duration)
            return std::unexpected(std::move(duration.error()));
        float const next_time = end_time + *duration;
        if (!is_finite(next_time) || !(next_time > end_time))
            return std::unexpected(
                SkyException::format("Invalid duration in sky flight path '{}'", path_key));
        compiled.keyframes.push_back({next_time, *pose});
        end_time = next_time;
    }
    cached = std::move(compiled);
    return {};
}

std::optional<Sky::PathPose> Sky::FlightPath::sample(float time) const {
    // Lower bound retains the old <= segment endpoint convention, including the
    // last frame. It also handles a backwards reference clock without a cursor.
    auto const keyframe = std::ranges::lower_bound(keyframes, time, {}, &PathKeyframe::end_time);
    if (keyframe == keyframes.end())
        return {};
    if (time == keyframe->end_time)
        return keyframe->pose;
    auto const from_origin = keyframe == keyframes.begin();
    auto const& previous = from_origin ? origin : std::prev(keyframe)->pose;
    float const previous_time = from_origin ? 0.0f : std::prev(keyframe)->end_time;
    float const fraction = (time - previous_time) / (keyframe->end_time - previous_time);
    return PathPose{lerp(fraction, previous.offset, keyframe->pose.offset),
                    lerp(fraction, previous.rotation, keyframe->pose.rotation)};
}

Vec2F Sky::get_star_offset() const {
    return (m_star_offset + m_path_offset);
}

float Sky::get_star_rotation() const {
    return m_star_rotation + m_path_rotation;
}

Vec2F Sky::get_world_offset() const {
    return m_world_offset + m_path_offset;
}

float Sky::get_world_rotation() const {
    return m_world_rotation + m_path_rotation;
}

float Sky::speedup_time() const {
    if (m_enter_hyperspace)
        return m_numeric_settings.hyperspace_speedup_time;
    else
        return m_numeric_settings.speedup_time;
}

float Sky::slowdown_time() const {
    if (m_enter_hyperspace)
        return m_numeric_settings.hyperspace_slowdown_time;
    else
        return m_numeric_settings.slowdown_time;
}

std::expected<Sky::PreparedSky, StarException> Sky::prepare_sky(SkyParameters parameters) const {
    auto finite_optional = [](std::optional<float> const& value) {
        return !value || is_finite(*value);
    };
    if (std::to_underlying(parameters.sky_type) > std::to_underlying(SkyType::Space))
        return std::unexpected(SkyException("Invalid SkyParameters type"));
    if (parameters.day_length &&
        (!is_finite(*parameters.day_length) || !(*parameters.day_length > 0)))
        return std::unexpected(SkyException("Sky day length must be finite and positive"));
    if (!finite_optional(parameters.space_level) || !finite_optional(parameters.surface_level))
        return std::unexpected(SkyException("Sky atmosphere levels must be finite"));
    if (parameters.space_level && parameters.surface_level) {
        float const range = *parameters.space_level - *parameters.surface_level;
        if (!is_finite(range) || !(range > 0))
            return std::unexpected(
                SkyException("Sky atmosphere space level must be above its surface level"));
    }

    auto assets = m_root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/sky.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto settings =
        parameters.settings.is_null() || (parameters.settings.is_type(Json::Type::Object) &&
                                          parameters.settings.size().value_or(1) == 0)
            ? std::move(*config)
            : json_merge(*config, parameters.settings);

    NumericSettings numeric{};
    struct NumericField {
        std::string_view name;
        std::reference_wrapper<float> location;
    };
    std::array fields{NumericField{"flyMaxVelocity", numeric.fly_max_velocity},
                      NumericField{"starVelocityFactor", numeric.star_velocity_factor},
                      NumericField{"correctionPower", numeric.correction_power},
                      NumericField{"flyingTimer", numeric.flying_timer},
                      NumericField{"dayTransitionTime", numeric.day_transition_time},
                      NumericField{"skyLevelExponent", numeric.sky_level_exponent},
                      NumericField{"flashTimer", numeric.flash_timer},
                      NumericField{"hyperspaceSpeedupTime", numeric.hyperspace_speedup_time},
                      NumericField{"speedupTime", numeric.speedup_time},
                      NumericField{"hyperspaceSlowdownTime", numeric.hyperspace_slowdown_time},
                      NumericField{"slowdownTime", numeric.slowdown_time}};
    for (auto const& field : fields) {
        auto value = settings.get_float(String(field.name));
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (!is_finite(*value))
            return std::unexpected(
                SkyException::format("Sky setting '{}' must be finite", field.name));
        field.location.get() = *value;
    }
    if (numeric.flying_timer < 0 || numeric.flash_timer < 0 || numeric.day_transition_time < 0 ||
        numeric.sky_level_exponent < 0)
        return std::unexpected(
            SkyException("Sky timers and atmosphere exponent must not be negative"));

    constexpr double max_float = std::numeric_limits<float>::max();
    auto const star_velocity = numeric.fly_max_velocity * numeric.star_velocity_factor;
    if (!is_finite(star_velocity))
        return std::unexpected(SkyException("Sky star velocity is out of range"));
    for (auto duration : {numeric.speedup_time, numeric.slowdown_time,
                          numeric.hyperspace_speedup_time, numeric.hyperspace_slowdown_time}) {
        if (!(duration > 0))
            return std::unexpected(
                SkyException("Sky warp acceleration and deceleration times must be positive"));
        if (std::abs(numeric.fly_max_velocity / 2.0 * duration) > max_float ||
            std::abs(star_velocity / 2.0 * duration) > max_float)
            return std::unexpected(SkyException("Sky warp movement is out of range"));
    }
    if (double(numeric.speedup_time) + numeric.flying_timer + numeric.slowdown_time > max_float ||
        double(numeric.hyperspace_speedup_time) + numeric.flying_timer +
                numeric.hyperspace_slowdown_time >
            max_float)
        return std::unexpected(SkyException("Total sky warp duration is out of range"));

    auto frames = settings.query("stars.frames");
    if (!frames)
        return std::unexpected(std::move(frames.error()));
    auto frame_count = frames->exact_int();
    if (!frame_count || !std::in_range<std::size_t>(*frame_count))
        return std::unexpected(
            SkyException("Sky star frame count must be a nonnegative integer in range"));
    auto const star_frames = static_cast<std::size_t>(*frame_count);
    auto star_list = settings.query("stars.list").and_then(json_to_string_list);
    if (!star_list)
        return std::unexpected(std::move(star_list.error()));
    auto hyper_star_list = settings.query("stars.hyperlist").and_then(json_to_string_list);
    if (!hyper_star_list)
        return std::unexpected(std::move(hyper_star_list.error()));
    if (star_frames && std::max(star_list->size(), hyper_star_list->size()) >
                           std::numeric_limits<std::size_t>::max() / star_frames)
        return std::unexpected(SkyException("Sky star texture count is out of range"));

    auto audio_lead_in = [&](String const& key) -> std::optional<float> {
        auto lead = settings.get_float(key);
        if (lead && is_finite(*lead))
            return *lead;
        (void)m_root.logger().warn("Skipping sky cue with invalid '{}': {}", key,
                                   lead ? "non-finite lead-in" : lead.error().what());
        return {};
    };
    numeric.enter_hyperspace_audio_lead_in = audio_lead_in("enterHyperspaceAudioLeadIn");
    numeric.exit_hyperspace_audio_lead_in = audio_lead_in("exitHyperspaceAudioLeadIn");

    auto definition =
        std::make_shared<SkyRenderDefinition const>(std::move(settings), std::move(parameters),
                                                    star_frames, std::move(*star_list),
                                                    std::move(*hyper_star_list));
    return PreparedSky{std::move(definition), numeric, {}};
}

void Sky::activate_sky(PreparedSky&& prepared) {
    m_definition = std::move(prepared.definition);
    m_numeric_settings = prepared.numeric_settings;
    m_flight_paths = std::move(prepared.paths);
    m_sky_parameters_updated = true;
    reset_presentation();
}

}  // namespace Star
