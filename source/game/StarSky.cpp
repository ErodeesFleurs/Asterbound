import star.format;
import star.json;
import star.json_codec;
import star.json_schema;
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

namespace Star {

Sky::Sky(InitializeTag, Root& root) : root_(root) {}

std::expected<std::shared_ptr<Sky>, StarException> Sky::create(Root& root) {
    return create_with_parameters_(root, SkyParameters{}, SkyType::Orbital);
}

std::expected<std::shared_ptr<Sky>, StarException>
Sky::create(Root& root, SkyParameters const& parameters, bool inOrbit) {
    return create_with_parameters_(root, parameters,
                                   inOrbit ? SkyType::Orbital : parameters.skyType);
}

std::expected<std::shared_ptr<Sky>, StarException>
Sky::create_with_parameters_(Root& root, SkyParameters parameters, SkyType type) {
    auto sky = std::make_shared<Sky>(InitializeTag{}, root);
    auto prepared = sky->prepare_sky_(std::move(parameters));
    if (!prepared)
        return std::unexpected(std::move(prepared.error()));

    // This order is the legacy wire field order, not declaration order.
    if (auto added = sky->netGroup_.add_net_elements(
            {sky->skyParametersNetState_, sky->skyTypeNetState_, sky->timeNetState_,
             sky->flyingTypeNetState_, sky->enterHyperspaceNetState_, sky->startInWarpNetState_,
             sky->worldMoveNetState_, sky->starMoveNetState_, sky->warpPhaseNetState_,
             sky->flyingTimerNetState_});
        !added)
        return std::unexpected(std::move(added.error()));
    sky->activate_sky_(std::move(*prepared));
    sky->skyType_ = type;
    return sky;
}

std::expected<void, StarException> Sky::start_flying(bool enterHyperspace, bool startInWarp,
                                                     Json settings) {
    auto flyingType = startInWarp ? FlyingType::Warp : FlyingType::Disembarking;
    auto phase = flyingType == lastFlyingType_ ? warpPhase_ : WarpPhase::SpeedingUp;
    if (settings.is_type(Json::Type::Object)) {
        auto parameters = definition_->parameters;
        parameters.settings = std::move(settings);
        auto prepared = prepare_sky_(std::move(parameters));
        if (!prepared)
            return std::unexpected(std::move(prepared.error()));
        if (auto path = prepare_flight_path_(*prepared->definition, prepared->numericSettings,
                                             prepared->paths, flyingType, phase);
            !path)
            return path;
        activate_sky_(std::move(*prepared));
    } else {
        if (auto path = prepare_flight_path_(*definition_, numericSettings_, flightPaths_,
                                             flyingType, phase);
            !path)
            return path;
        reset_presentation();
    }
    flyingType_ = flyingType;
    flyingTimer_ = 0;
    enterHyperspace_ = enterHyperspace;
    startInWarp_ = startInWarp;
    return {};
}

std::expected<void, StarException> Sky::stop_flying_at(std::optional<SkyParameters> destination) {
    if (!destination) {
        destWorld_.reset();
        return {};
    }
    auto prepared = prepare_sky_(std::move(*destination));
    if (!prepared)
        return std::unexpected(std::move(prepared.error()));
    if (auto path =
            prepare_flight_path_(*prepared->definition, prepared->numericSettings, prepared->paths,
                                 FlyingType::Arriving, WarpPhase::SlowingDown);
        !path)
        return path;
    destWorld_ = std::move(*prepared);
    return {};
}

std::expected<void, StarException> Sky::jump_to(SkyParameters parameters) {
    auto prepared = prepare_sky_(std::move(parameters));
    if (!prepared)
        return std::unexpected(std::move(prepared.error()));
    if (auto path = prepare_flight_path_(*prepared->definition, prepared->numericSettings,
                                         prepared->paths, flyingType_, warpPhase_);
        !path)
        return path;
    activate_sky_(std::move(*prepared));
    return {};
}

std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
Sky::write_update(std::uint64_t fromVersion, NetCompatibilityRules rules) {
    if (auto stored = write_net_states_(); !stored)
        return std::unexpected(std::move(stored.error()));
    return netGroup_.write_net_state(fromVersion, rules);
}

std::expected<void, StarException> Sky::read_update(ByteArray const& data,
                                                    NetCompatibilityRules rules) {
    if (data.empty())
        return {};

    auto previous = wire_state_();
    auto decoded = netGroup_.read_net_state(data, 0.0f, rules);
    bool const parametersUpdated = skyParametersNetState_.pull_updated();
    if (decoded)
        decoded = read_net_states_(parametersUpdated);
    if (!decoded) {
        // The group mutates fields as it goes, even if a later field or Sky preparation
        // fails. A later sparse delta must start from the last accepted scalar fields.
        set_wire_state_(previous);
        // Parameters only participate when received in this packet; discard the
        // update flag above and regenerate the accepted payload if we ever publish.
        skyParametersUpdated_ |= parametersUpdated;
    }
    return decoded;
}

void Sky::state_update() {
    apply_flight_transitions_(true);
}

void Sky::apply_flight_transitions_(bool local) {
    bool const changedType = lastFlyingType_ != flyingType_;
    if (changedType || lastWarpPhase_ != warpPhase_)
        reset_presentation();
    if (changedType) {
        flyingTimer_ = 0;
        if (flyingType_ == FlyingType::Warp) {
            if (local) {
                warpPhase_ = WarpPhase::SpeedingUp;
                if (startInWarp_) {
                    if (enterHyperspace_)
                        warpPhase_ = WarpPhase::Maintain;
                    else
                        flyingTimer_ = speedup_time_();
                    lastWarpPhase_ = warpPhase_;
                }
            }

            float maxVelocity = numericSettings_.flyMaxVelocity;
            float const starVelocity = maxVelocity * numericSettings_.starVelocityFactor;
            worldMoveOffset_ =
                Vec2F::with_angle(pathRotation_,
                                  static_cast<float>(maxVelocity / 2.0 * speedup_time_()));
            starMoveOffset_ =
                Vec2F::with_angle(0, static_cast<float>(starVelocity / 2.0 * speedup_time_()));
        } else if (flyingType_ == FlyingType::Arriving) {
            sentSfx_ = false;
            worldOffset_ = {};
            starOffset_ = {};
        }
    }

    if (flyingType_ == FlyingType::Warp &&
        (lastWarpPhase_ != warpPhase_ ||
         (!local && changedType && warpPhase_ == WarpPhase::SlowingDown))) {
        flyingTimer_ = 0;
        if (warpPhase_ == WarpPhase::SpeedingUp)
            sentSfx_ = false;
        else if (warpPhase_ == WarpPhase::Maintain)
            enter_hyperspace_();
        else if (warpPhase_ == WarpPhase::SlowingDown)
            exit_hyperspace_();
    }
    lastFlyingType_ = flyingType_;
    lastWarpPhase_ = warpPhase_;
}

std::expected<void, StarException> Sky::update(double dt) {
    auto const time = referenceClock_ ? referenceClock_->time() : time_ + dt;
    // The first tick uses its caller's duration; later ones follow clock corrections.
    if (referenceClock_ && clockTrackingTime_)
        dt = time - *clockTrackingTime_;
    auto const flashTimer = std::max(0.0, flashTimer_ - dt);
    if (classify_finite(time, dt, flashTimer) != std::array{true, true, true})
        return std::unexpected(SkyException("Sky clock or update duration is out of range"));
    auto nextType = flyingType_;
    auto nextPhase = warpPhase_;
    bool arriveAtDestination = false;
    double flyingTimer = flyingTimer_;
    auto starOffset = starOffset_;
    auto worldOffset = worldOffset_;
    PathPose pose{pathOffset_, pathRotation_};
    if (flying()) {
        flyingTimer += dt;
        if (!is_finite(flyingTimer) || std::abs(flyingTimer) > std::numeric_limits<float>::max())
            return std::unexpected(SkyException("Sky flight timer is out of range"));

        if (flyingType_ == FlyingType::Disembarking) {
            if (!flightPaths_.disembark->sample(static_cast<float>(flyingTimer), pose))
                nextType = FlyingType::Warp;
        } else if (flyingType_ == FlyingType::Arriving) {
            if (!flightPaths_.arrival->sample(static_cast<float>(flyingTimer), pose))
                nextType = FlyingType::None;

            starOffset -= starOffset * numericSettings_.correctionPower;
            worldOffset -= worldOffset * numericSettings_.correctionPower;
        } else {
            float const direction = warpPhase_ == WarpPhase::SlowingDown ? -1.0f : 1.0f;
            double progress = 1.0;
            if (warpPhase_ == WarpPhase::SpeedingUp)
                progress = flyingTimer / speedup_time_();
            else if (warpPhase_ == WarpPhase::SlowingDown)
                progress = 1 - flyingTimer / slowdown_time_();

            // Only the interior of the ramp uses the fraction. Round before testing its edge.
            float const fraction = static_cast<float>(std::clamp(progress, -1.0, 1.0));

            if (std::abs(fraction) < 1.0f) {
                float const percentage = fraction * fraction;
                starOffset =
                    (direction * starMoveOffset_ * percentage).rotate(-get_star_rotation_());
                worldOffset =
                    (direction * worldMoveOffset_ * percentage).rotate(-get_world_rotation_());
            } else {
                double const distance =
                    numericSettings_.flyMaxVelocity * dt * numericSettings_.starVelocityFactor;
                if (!is_finite(distance) || std::abs(distance) > std::numeric_limits<float>::max())
                    return std::unexpected(SkyException("Sky flight movement is out of range"));
                starOffset +=
                    Vec2F::with_angle(-get_star_rotation_(), static_cast<float>(distance));
                worldOffset = worldMoveOffset_;
            }

            if (warpPhase_ == WarpPhase::SpeedingUp && flyingTimer >= speedup_time_()) {
                if (enterHyperspace_)
                    nextPhase = WarpPhase::Maintain;
                else
                    arriveAtDestination = destWorld_.has_value();
            } else if (warpPhase_ == WarpPhase::Maintain &&
                       flyingTimer >= numericSettings_.flyingTimer) {
                arriveAtDestination = destWorld_.has_value();
            } else if (warpPhase_ == WarpPhase::SlowingDown && flyingTimer >= slowdown_time_()) {
                nextType = FlyingType::Arriving;
            }
        }
        if (classify_finite(starOffset[0] + pose.offset[0], starOffset[1] + pose.offset[1],
                            worldOffset[0] + pose.offset[0], worldOffset[1] + pose.offset[1],
                            pose.rotation) != std::array{true, true, true, true, true})
            return std::unexpected(SkyException("Sky flight pose is out of range"));
    } else {
        starOffset = {};
        worldOffset = {};
        pose = {};
    }

    double starRotation = 0;
    if (nextType == FlyingType::None) {
        double const dayLength = this->day_length();
        // Keep ordinary tick arithmetic unchanged. Reduce exceptionally large jumps
        // before multiplying so even extreme finite clock corrections cannot overflow.
        double const rotationDt =
            std::abs(dt) <= std::numeric_limits<float>::max() ? dt : std::fmod(dt, dayLength);
        starRotation =
            normalize_angle(starRotation_ + rotationDt / dayLength * 2 * std::numbers::pi);
    }

    time_ = time;
    if (referenceClock_)
        clockTrackingTime_ = time;
    flashTimer_ = flashTimer;
    flyingTimer_ = flyingTimer;
    starOffset_ = starOffset;
    worldOffset_ = worldOffset;
    pathOffset_ = pose.offset;
    pathRotation_ = pose.rotation;
    if (!flying())
        worldRotation_ = 0;
    flyingType_ = nextType;
    warpPhase_ = nextPhase;
    if (arriveAtDestination) {
        activate_sky_(std::move(*destWorld_));
        destWorld_.reset();
        warpPhase_ = WarpPhase::SlowingDown;
    }
    apply_flight_transitions_(true);
    starRotation_ = starRotation;
    return {};
}

void Sky::set_type(SkyType skyType) {
    if (skyType_ != skyType)
        reset_presentation();
    skyType_ = skyType;
}

SkyType Sky::type() const {
    return skyType_;
}

bool Sky::in_space() const {
    return skyType_ == SkyType::Orbital || skyType_ == SkyType::Warp || skyType_ == SkyType::Space;
}

std::uint64_t Sky::seed() const {
    return definition_->parameters.seed;
}

float Sky::day_length() const {
    return definition_->parameters.dayLength.value_or(DEFAULT_DAY_LENGTH);
}

std::uint32_t Sky::day() const {
    if (!definition_->parameters.dayLength)
        return 0;
    return static_cast<std::uint32_t>(
        std::clamp(std::floor(epoch_time() / day_length()), 0.0,
                   double(std::numeric_limits<std::uint32_t>::max())));
}

float Sky::time_of_day() const {
    if (!definition_->parameters.dayLength)
        return 0;
    return static_cast<float>(std::fmod(epoch_time(), static_cast<double>(day_length())));
}

double Sky::epoch_time() const {
    return time_;
}

void Sky::set_epoch_time(double epochTime) {
    if (!is_finite(epochTime))
        return;
    reset_presentation();
    time_ = epochTime;
}

float Sky::altitude() const {
    return altitude_;
}

void Sky::set_altitude(float altitude) {
    if (is_finite(altitude))
        altitude_ = altitude;
}

void Sky::set_reference_clock(std::shared_ptr<Clock const> const& referenceClock) {
    reset_presentation();
    referenceClock_ = referenceClock;
    if (referenceClock_)
        time_ = referenceClock_->time();
    clockTrackingTime_.reset();
}

std::shared_ptr<Clock const> Sky::reference_clock() const {
    return referenceClock_;
}

std::expected<String, StarException> Sky::ambient_noise() const {
    if (flying()) {
        if (flyingType_ == FlyingType::Warp && warpPhase_ == WarpPhase::Maintain) {
            return definition_->settings.query<String>("hyperspaceAudio");
        } else {
            return definition_->settings.query<String>("engineAudio");
        }
    }

    return "";
}

std::expected<List<std::shared_ptr<AudioInstance>>, StarException> Sky::pull_sounds() {
    List<std::shared_ptr<AudioInstance>> res;
    if (sentSfx_)
        return res;

    std::string_view cue;
    if (flyingType_ == FlyingType::Warp) {
        std::optional<float> trigger;
        if (warpPhase_ == WarpPhase::SpeedingUp) {
            cue = "enterHyperspaceAudio";
            if (enterHyperspace_ && numericSettings_.enterHyperspaceAudioLeadIn)
                trigger = speedup_time_() - *numericSettings_.enterHyperspaceAudioLeadIn;
        } else if (warpPhase_ == WarpPhase::Maintain) {
            cue = "exitHyperspaceAudio";
            if (numericSettings_.exitHyperspaceAudioLeadIn)
                trigger =
                    numericSettings_.flyingTimer - *numericSettings_.exitHyperspaceAudioLeadIn;
        } else {
            return res;
        }
        if (!trigger || !is_finite(*trigger) || *trigger < 0) {
            sentSfx_ = true;
            return res;
        }
        if (flyingTimer_ < *trigger)
            return res;
    } else if (flyingType_ == FlyingType::Arriving) {
        cue = "arrivalAudio";
    } else {
        return res;
    }

    sentSfx_ = true;
    auto assets = root_.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto instance = definition_->settings.get<String>(String(cue))
                        .and_then([&](String const& path) { return (*assets)->audio(path); })
                        .and_then([](std::shared_ptr<Audio const> const& audio) {
                            return AudioInstance::create(*audio);
                        });
    if (instance)
        res.push_back(std::move(*instance));
    else if (auto logged = root_.logger().warn_exception(Star::format("Skipping sky cue '{}'", cue),
                                                         instance.error());
             !logged)
        return std::unexpected(std::move(logged.error()));
    return res;
}

float Sky::space_level() const {
    return space_level_(altitude_);
}

float Sky::space_level_(float altitude) const {
    auto const& parameters = definition_->parameters;
    if (type() == SkyType::Atmospheric && parameters.spaceLevel && parameters.surfaceLevel) {
        auto const space = *parameters.spaceLevel;
        auto const surface = *parameters.surfaceLevel;
        if (altitude <= surface)
            return 0.0f;
        if (altitude >= space)
            return 1.0f;
        return (altitude - surface) / (space - surface);
    }
    return 1.0f;
}

namespace {

constexpr bool in_orbit_or_warp(SkyType type) noexcept {
    return type == SkyType::Orbital || type == SkyType::Warp;
}

float sample_orbit_angle(float timeOfDay, float dayLength) {
    return static_cast<float>(2 * std::numbers::pi * timeOfDay / dayLength);
}

float sample_day_level(float cycle) {
    // Blend evenly between 0.0 at midnight and 1.0 at midday and back.
    if (cycle < 1.0)
        return cycle / 2 + 0.5f;
    if (cycle > 3.0)
        return (cycle - 3) / 2;
    return static_cast<float>(1.0 - (cycle - 1.0) / 2);
}

float sample_day_cycle(float transitionDuration, float dayLength, float timeOfDay) {
    float const transitionTime = transitionDuration / 2;
    // Time of day starts at mid-dawn; shift to the beginning of morning.
    float const shiftedTime = positive_mod(timeOfDay + transitionTime / 2, dayLength);

    // Beginning/end of morning, beginning/end of evening, then next morning.
    Array<float, 5> const transitionPositions = {0.0f, transitionTime, dayLength / 2,
                                                 dayLength / 2 + transitionTime, dayLength};
    constexpr Array<float, 5> TRANSITION_VALUES = {-1.0f, 1.0f, 1.0f, 3.0f, 3.0f};
    return positive_mod(parametric_interpolate2(transitionPositions, TRANSITION_VALUES, shiftedTime,
                                                SinWeightOperator<float>(), BoundMode::Clamp),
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
    std::array const colors = {std::cref(coloring.morningLightColor),
                               std::cref(coloring.dayLightColor),
                               std::cref(coloring.eveningLightColor),
                               std::cref(coloring.nightLightColor)};
    return blend.mix(colors[blend.first].get(), colors[blend.second].get());
}

std::pair<Color, Color> sample_sky_rect_colors(SkyColoring const& coloring,
                                               SkyColorBlend const& blend, float alpha) {
    std::array const colors = {std::cref(coloring.morningColors), std::cref(coloring.dayColors),
                               std::cref(coloring.eveningColors), std::cref(coloring.nightColors)};
    auto const& low = colors[blend.first].get();
    auto const& high = colors[blend.second].get();
    auto top = blend.mix(low.first, high.first);
    auto bottom = blend.mix(low.second, high.second);
    // Preserve byte-space truncation rather than rounding normalized alpha.
    auto fade = [alpha](Color& color) {
        color.set_alpha(static_cast<std::uint8_t>(static_cast<float>(color.alpha()) * alpha));
    };
    fade(top);
    fade(bottom);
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
    return sample_day_cycle(numericSettings_.dayTransitionTime, day_length(), time_of_day());
}

float Sky::sky_alpha() const {
    return sky_alpha_(altitude_);
}

float Sky::sky_alpha_(float altitude) const {
    if (skyType_ != SkyType::Atmospheric)
        return 0.0f;
    float const skyLevel = 1.0f - space_level_(altitude);
    return std::clamp(std::pow(skyLevel, numericSettings_.skyLevelExponent), 0.0f, 1.0f);
}

Color Sky::environment_light() const {
    if (in_orbit_or_warp(skyType_))
        return Color::PALETTE_BLACK;
    auto const& coloring = definition_->parameters.skyColoring;
    if (auto value = coloring.maybe_left_ref())
        return sample_environment_light(value->get(), sample_color_blend(day_cycle()));
    return coloring.right_ref();
}

Color Sky::main_sky_color() const {
    if (auto coloring = definition_->parameters.skyColoring.maybe_left_ref())
        return coloring->get().mainColor;

    return Color::PALETTE_BLACK;
}

Color Sky::sky_flash_color() const {
    return sky_flash_color_(flashTimer_);
}

Color Sky::sky_flash_color_(double timer) const {
    Color res = Color::PALETTE_WHITE;
    float duration = numericSettings_.flashTimer;
    res.set_alpha_f(duration == 0.0f ? 0.0f
                                     : static_cast<float>(std::clamp(timer / duration, 0.0, 1.0)));
    return res;
}

bool Sky::flying() const {
    return flyingType_ != FlyingType::None;
}

FlyingType Sky::flying_type() const {
    return flyingType_;
}

float Sky::warp_progress() const {
    if (flyingType_ == FlyingType::Warp) {
        auto warpTime = speedup_time_() + numericSettings_.flyingTimer + slowdown_time_();
        auto timer = flyingTimer_;
        if (warpPhase_ < WarpPhase::SpeedingUp)
            timer += speedup_time_();
        if (warpPhase_ < WarpPhase::Maintain)
            timer += numericSettings_.flyingTimer;
        constexpr double MAX_PROGRESS = std::numeric_limits<float>::max();
        return static_cast<float>(std::clamp(timer / warpTime, -MAX_PROGRESS, MAX_PROGRESS));
    }
    return 0.0;
}

WarpPhase Sky::warp_phase() const {
    return warpPhase_;
}

bool Sky::in_hyperspace() const {
    return flyingType_ == FlyingType::Warp && enterHyperspace_;
}

SkyRenderData Sky::render_data(float interpolation) const {
    SkyRenderData sample;
    sample.definition = definition_;
    sample.type = skyType_;
    sample.dayLength = day_length();
    sample.epochTime = epoch_time();
    sample.starOffset = get_star_offset_();
    sample.starRotation = get_star_rotation_();
    sample.worldOffset = get_world_offset_();
    sample.worldRotation = get_world_rotation_();

    float altitude = altitude_;
    double flashTimer = flashTimer_;
    if (previousMotion_ && interpolation < 1.0f) {
        float const alpha = std::max(interpolation, 0.0f);
        sample.presentationAlpha = alpha;
        auto const& previous = *previousMotion_;
        sample.epochTime = std::lerp(previous.time, sample.epochTime, static_cast<double>(alpha));
        altitude = std::lerp(previous.altitude, altitude, alpha);
        flashTimer = std::lerp(previous.flashTimer, flashTimer, static_cast<double>(alpha));
        sample.starOffset = lerp(alpha, previous.starOffset, sample.starOffset);
        sample.starRotation = angle_lerp(alpha, previous.starRotation, sample.starRotation);
        sample.worldOffset = lerp(alpha, previous.worldOffset, sample.worldOffset);
        sample.worldRotation = angle_lerp(alpha, previous.worldRotation, sample.worldRotation);
    }

    // Evaluate the nonlinear fades at the same instant as the orbiters, not
    // from a blend of already quantized colors at the ends of the tick.
    auto const& parameters = sample.definition->parameters;
    sample.timeOfDay =
        parameters.dayLength
            ? static_cast<float>(std::fmod(sample.epochTime, double(sample.dayLength)))
            : 0.0f;
    sample.orbitAngle = sample_orbit_angle(sample.timeOfDay, sample.dayLength);
    sample.skyAlpha = sky_alpha_(altitude);
    sample.flashColor = sky_flash_color_(flashTimer);
    bool const unlit = in_orbit_or_warp(sample.type);
    float const cycle = unlit ? 3.0f
                              : sample_day_cycle(numericSettings_.dayTransitionTime,
                                                 sample.dayLength, sample.timeOfDay);
    sample.dayLevel = sample_day_level(cycle);
    if (auto value = parameters.skyColoring.maybe_left_ref()) {
        auto const& coloring = value->get();
        auto const blend = sample_color_blend(cycle);
        sample.environmentLight =
            unlit ? Color::PALETTE_BLACK : sample_environment_light(coloring, blend);
        sample.mainSkyColor = coloring.mainColor;
        std::tie(sample.topRectColor, sample.bottomRectColor) =
            sample_sky_rect_colors(coloring, blend, sample.skyAlpha);
    } else {
        sample.environmentLight = unlit ? Color::PALETTE_BLACK : parameters.skyColoring.right_ref();
        sample.mainSkyColor = Color::PALETTE_BLACK;
        sample.topRectColor = Color::PALETTE_CLEAR;
        sample.bottomRectColor = Color::PALETTE_CLEAR;
    }
    return sample;
}

void Sky::reset_presentation() {
    previousMotion_.reset();
}

void Sky::begin_update() {
    // The client publishes this tick's window altitude before the environment
    // phase. The previous window is valid only within the same sky history.
    float const previousAltitude = previousMotion_ ? previousMotion_->currentAltitude : altitude_;
    previousMotion_ = PresentationMotion{time_,
                                         flashTimer_,
                                         previousAltitude,
                                         altitude_,
                                         get_star_offset_(),
                                         get_star_rotation_(),
                                         get_world_offset_(),
                                         get_world_rotation_()};
}

Sky::WireState Sky::wire_state_() const {
    return {skyTypeNetState_.get(),         timeNetState_.get(),        flyingTypeNetState_.get(),
            enterHyperspaceNetState_.get(), startInWarpNetState_.get(), worldMoveNetState_.get(),
            starMoveNetState_.get(),        warpPhaseNetState_.get(),   flyingTimerNetState_.get()};
}

void Sky::set_wire_state_(WireState const& state) {
    skyTypeNetState_.set(state.type);
    timeNetState_.set(state.time);
    flyingTypeNetState_.set(state.flyingType);
    enterHyperspaceNetState_.set(state.enterHyperspace);
    startInWarpNetState_.set(state.startInWarp);
    worldMoveNetState_.set(state.worldMoveOffset);
    starMoveNetState_.set(state.starMoveOffset);
    warpPhaseNetState_.set(state.warpPhase);
    flyingTimerNetState_.set(state.flyingTimer);
}

std::expected<void, StarException> Sky::write_net_states_() {
    if (skyParametersUpdated_) {
        auto json = definition_->parameters.to_json();
        if (!json)
            return std::unexpected(std::move(json.error()));
        auto bytes = DataStreamBuffer::serialize<Json>(*json);
        if (!bytes)
            return std::unexpected(std::move(bytes.error()));
        if (skyParametersNetState_.get() != *bytes) {
            skyParametersNetState_.push(std::move(*bytes));
            (void)skyParametersNetState_.pull_updated();
        }
        skyParametersUpdated_ = false;
    }

    set_wire_state_({std::to_underlying(skyType_), time_, std::to_underlying(flyingType_),
                     enterHyperspace_, startInWarp_, worldMoveOffset_, starMoveOffset_,
                     std::to_underlying(warpPhase_), static_cast<float>(flyingTimer_)});
    return {};
}

std::expected<void, StarException> Sky::read_net_states_(bool parametersUpdated) {
    auto const state = wire_state_();
    if (state.type < std::to_underlying(SkyType::Barren) ||
        state.type > std::to_underlying(SkyType::Space) ||
        state.flyingType > std::to_underlying(FlyingType::Arriving) ||
        state.warpPhase < std::to_underlying(WarpPhase::SlowingDown) ||
        state.warpPhase > std::to_underlying(WarpPhase::SpeedingUp))
        return std::unexpected(SkyException("Invalid sky network type or flight phase"));
    if (classify_finite(state.time, state.flyingTimer, state.worldMoveOffset[0],
                        state.worldMoveOffset[1], state.starMoveOffset[0],
                        state.starMoveOffset[1]) != std::array{true, true, true, true, true, true})
        return std::unexpected(SkyException("Non-finite sky network clock or flight movement"));

    auto const flyingType = static_cast<FlyingType>(state.flyingType);
    auto const warpPhase = static_cast<WarpPhase>(state.warpPhase);
    if (parametersUpdated) {
        DataStreamReader reader(skyParametersNetState_.get().span());
        auto json = reader.read<Json>();
        if (!json)
            return std::unexpected(std::move(json.error()));
        auto atEnd = reader.at_end();
        if (!atEnd)
            return std::unexpected(std::move(atEnd.error()));
        if (!*atEnd)
            return std::unexpected(SkyException("Trailing data in sky network parameters"));
        auto parameters = SkyParameters::create(*json);
        if (!parameters)
            return std::unexpected(std::move(parameters.error()));
        auto prepared = prepare_sky_(std::move(*parameters));
        if (!prepared)
            return std::unexpected(std::move(prepared.error()));
        if (auto path = prepare_flight_path_(*prepared->definition, prepared->numericSettings,
                                             prepared->paths, flyingType, warpPhase);
            !path)
            return path;
        activate_sky_(std::move(*prepared));
        // The received payload already describes the committed parameters.
        skyParametersUpdated_ = false;
    } else {
        if (auto path = prepare_flight_path_(*definition_, numericSettings_, flightPaths_,
                                             flyingType, warpPhase);
            !path)
            return path;
        reset_presentation();
    }

    time_ = state.time;
    enterHyperspace_ = state.enterHyperspace;
    startInWarp_ = state.startInWarp;
    flyingType_ = flyingType;
    warpPhase_ = warpPhase;
    apply_flight_transitions_(false);
    skyType_ = static_cast<SkyType>(state.type);
    if (!netInit_) {
        netInit_ = true;
        flyingTimer_ = state.flyingTimer;
        worldMoveOffset_ = state.worldMoveOffset;
        starMoveOffset_ = state.starMoveOffset;
    }
    return {};
}

void Sky::enter_hyperspace_() {
    flashTimer_ = numericSettings_.flashTimer;
    set_type(SkyType::Warp);
    sentSfx_ = false;
}

void Sky::exit_hyperspace_() {
    auto const& origin = flightPaths_.arrival->origin;
    pathOffset_ = origin.offset;
    pathRotation_ = origin.rotation;
    flashTimer_ = numericSettings_.flashTimer;
    set_type(SkyType::Orbital);
    sentSfx_ = false;

    float const maxVelocity = numericSettings_.flyMaxVelocity;
    float const starVelocity = maxVelocity * numericSettings_.starVelocityFactor;
    worldOffset_ = worldMoveOffset_ =
        Vec2F::with_angle(0, static_cast<float>(maxVelocity / 2.0 * slowdown_time_()));
    starOffset_ = starMoveOffset_ =
        Vec2F::with_angle(0, static_cast<float>(starVelocity / 2.0 * slowdown_time_()));
    worldRotation_ = 0;
    starRotation_ = 0;
}

std::expected<void, StarException>
Sky::prepare_flight_path_(SkyRenderDefinition const& definition, NumericSettings const& numeric,
                          FlightPaths& paths, FlyingType flyingType, WarpPhase warpPhase) {
    bool const disembark = flyingType == FlyingType::Disembarking;
    bool const arrival = flyingType == FlyingType::Arriving ||
                         (flyingType == FlyingType::Warp && warpPhase == WarpPhase::SlowingDown);
    if (!disembark && !arrival)
        return {};
    auto& cached = disembark ? paths.disembark : paths.arrival;
    if (cached)
        return {};

    auto const& settings = definition.settings;
    auto const space = definition.parameters.skyType == SkyType::Space;
    auto const originKey =
        disembark ? (space ? String("spaceDisembarkOrigin") : String("disembarkOrigin"))
                  : (space ? String("spaceArrivalOrigin") : String("arrivalOrigin"));
    auto const pathKey = disembark
                             ? (space ? String("spaceDisembarkPath") : String("disembarkPath"))
                             : (space ? String("spaceArrivalPath") : String("arrivalPath"));
    auto parsePose = [](Json const& value) -> std::expected<PathPose, StarException> {
        constexpr auto SCHEMA =
            json_read_schema(json_fields::read_required("offset", &PathPose::offset),
                             json_fields::read_required("rotation", &PathPose::rotation));
        PathPose pose;
        if (auto read = SCHEMA.read_into(value, pose); !read)
            return std::unexpected(std::move(read.error()));
        if (classify_finite(pose.offset[0], pose.offset[1], pose.rotation) !=
            std::array{true, true, true})
            return std::unexpected(SkyException("Non-finite sky flight pose"));
        pose.rotation = static_cast<float>(pose.rotation * constants::DEGREES_TO_RADIANS);
        return pose;
    };

    auto origin = settings.get(originKey).and_then(parsePose);
    if (!origin)
        return std::unexpected(std::move(origin.error()));
    if (arrival) {
        float const worldVelocity = numeric.flyMaxVelocity;
        float const starVelocity = worldVelocity * numeric.starVelocityFactor;
        for (auto duration : {numeric.slowdownTime, numeric.hyperspaceSlowdownTime}) {
            float const worldPosition =
                origin->offset[0] + static_cast<float>(worldVelocity / 2.0 * duration);
            float const starPosition =
                origin->offset[0] + static_cast<float>(starVelocity / 2.0 * duration);
            if (classify_finite(worldPosition, starPosition) != std::array{true, true})
                return std::unexpected(
                    SkyException("Sky arrival origin and movement exceed the position range"));
        }
    }
    auto path = settings.get(pathKey).and_then(&Json::array_ptr);
    if (!path)
        return std::unexpected(std::move(path.error()));
    FlightPath compiled{*origin, {}};
    compiled.keyframes.reserve((*path)->size());
    float endTime = 0;
    for (auto const& entry : **path) {
        auto pose = parsePose(entry);
        if (!pose)
            return std::unexpected(std::move(pose.error()));
        auto duration = entry.get<float>("time");
        if (!duration)
            return std::unexpected(std::move(duration.error()));
        float const nextTime = endTime + *duration;
        if (!is_finite(nextTime) || (*duration != 0 && !(nextTime > endTime)))
            return std::unexpected(
                SkyException::format("Invalid duration in sky flight path '{}'", pathKey));
        compiled.keyframes.push_back({nextTime, *pose});
        endTime = nextTime;
    }
    cached = std::move(compiled);
    return {};
}

bool Sky::FlightPath::sample(float time, PathPose& pose) const {
    if (keyframes.empty())
        return false;

    // Keep the timed segment's endpoint at an exact match. After that instant,
    // lower_bound skips every jump there, so interpolation starts at the last one.
    auto keyframe = std::ranges::lower_bound(keyframes, time, {}, &PathKeyframe::endTime);
    bool const active = keyframe != keyframes.end();
    if (!active)
        --keyframe;
    auto const fromOrigin = keyframe == keyframes.begin();
    float const previousTime = fromOrigin ? 0.0f : std::prev(keyframe)->endTime;
    if (keyframe->endTime == previousTime) {
        // A clock correction can precede an initial jump. A tick can also cross
        // a terminal jump (including an entirely instantaneous path).
        pose = time < previousTime ? origin : keyframe->pose;
    } else if (time == keyframe->endTime) {
        pose = keyframe->pose;
    } else if (active) {
        auto const& previous = fromOrigin ? origin : std::prev(keyframe)->pose;
        float const fraction = (time - previousTime) / (keyframe->endTime - previousTime);
        pose = {lerp(fraction, previous.offset, keyframe->pose.offset),
                lerp(fraction, previous.rotation, keyframe->pose.rotation)};
    }
    return active;
}

Vec2F Sky::get_star_offset_() const {
    return (starOffset_ + pathOffset_);
}

float Sky::get_star_rotation_() const {
    return static_cast<float>(starRotation_ + pathRotation_);
}

Vec2F Sky::get_world_offset_() const {
    return worldOffset_ + pathOffset_;
}

float Sky::get_world_rotation_() const {
    return worldRotation_ + pathRotation_;
}

float Sky::speedup_time_() const {
    if (enterHyperspace_)
        return numericSettings_.hyperspaceSpeedupTime;
    else
        return numericSettings_.speedupTime;
}

float Sky::slowdown_time_() const {
    if (enterHyperspace_)
        return numericSettings_.hyperspaceSlowdownTime;
    else
        return numericSettings_.slowdownTime;
}

std::expected<Sky::PreparedSky, StarException> Sky::prepare_sky_(SkyParameters parameters) const {
    auto finiteOptional = [](std::optional<float> const& value) {
        return !value || is_finite(*value);
    };
    if (std::to_underlying(parameters.skyType) > std::to_underlying(SkyType::Space))
        return std::unexpected(SkyException("Invalid SkyParameters type"));
    if (!finiteOptional(parameters.dayLength))
        return std::unexpected(SkyException("Sky day length must be finite"));
    // Modded worlds can send zero for a sky without a day cycle.
    if (parameters.dayLength && *parameters.dayLength <= 0)
        parameters.dayLength.reset();
    if (!finiteOptional(parameters.spaceLevel) || !finiteOptional(parameters.surfaceLevel))
        return std::unexpected(SkyException("Sky atmosphere levels must be finite"));
    if (parameters.spaceLevel && parameters.surfaceLevel) {
        float const range = *parameters.spaceLevel - *parameters.surfaceLevel;
        if (!is_finite(range) || !(range > 0))
            return std::unexpected(
                SkyException("Sky atmosphere space level must be above its surface level"));
    }

    auto assets = root_.assets();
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
    constexpr auto NUMBER = [](std::string_view key, float NumericSettings::* member) {
        return json_fields::
            read_required(key, member,
                          json_fields::checked_value<float>(
                              [key](float const& value) -> std::expected<void, StarException> {
                                  if (!is_finite(value))
                                      return std::unexpected(
                                          SkyException::format("Sky setting '{}' must be finite",
                                                               key));
                                  return {};
                              }));
    };
    constexpr auto SCHEMA =
        json_read_schema(NUMBER("flyMaxVelocity", &NumericSettings::flyMaxVelocity),
                         NUMBER("starVelocityFactor", &NumericSettings::starVelocityFactor),
                         NUMBER("correctionPower", &NumericSettings::correctionPower),
                         NUMBER("flyingTimer", &NumericSettings::flyingTimer),
                         NUMBER("dayTransitionTime", &NumericSettings::dayTransitionTime),
                         NUMBER("skyLevelExponent", &NumericSettings::skyLevelExponent),
                         NUMBER("flashTimer", &NumericSettings::flashTimer),
                         NUMBER("hyperspaceSpeedupTime", &NumericSettings::hyperspaceSpeedupTime),
                         NUMBER("speedupTime", &NumericSettings::speedupTime),
                         NUMBER("hyperspaceSlowdownTime", &NumericSettings::hyperspaceSlowdownTime),
                         NUMBER("slowdownTime", &NumericSettings::slowdownTime));
    if (auto read = SCHEMA.read_into(settings, numeric); !read)
        return std::unexpected(std::move(read.error()));
    if (numeric.flyingTimer < 0 || numeric.flashTimer < 0 || numeric.dayTransitionTime < 0 ||
        numeric.skyLevelExponent < 0)
        return std::unexpected(
            SkyException("Sky timers and atmosphere exponent must not be negative"));

    constexpr double MAX_FLOAT = std::numeric_limits<float>::max();
    auto const starVelocity = numeric.flyMaxVelocity * numeric.starVelocityFactor;
    if (!is_finite(starVelocity))
        return std::unexpected(SkyException("Sky star velocity is out of range"));
    for (auto duration : {numeric.speedupTime, numeric.slowdownTime, numeric.hyperspaceSpeedupTime,
                          numeric.hyperspaceSlowdownTime}) {
        if (!(duration > 0))
            return std::unexpected(
                SkyException("Sky warp acceleration and deceleration times must be positive"));
        if (std::abs(numeric.flyMaxVelocity / 2.0 * duration) > MAX_FLOAT ||
            std::abs(starVelocity / 2.0 * duration) > MAX_FLOAT)
            return std::unexpected(SkyException("Sky warp movement is out of range"));
    }
    if (double(numeric.speedupTime) + numeric.flyingTimer + numeric.slowdownTime > MAX_FLOAT ||
        double(numeric.hyperspaceSpeedupTime) + numeric.flyingTimer +
                numeric.hyperspaceSlowdownTime >
            MAX_FLOAT)
        return std::unexpected(SkyException("Total sky warp duration is out of range"));

    auto frames = settings.query("stars.frames");
    if (!frames)
        return std::unexpected(std::move(frames.error()));
    auto frameCount = frames->exact_int();
    if (!frameCount || !std::in_range<std::size_t>(*frameCount))
        return std::unexpected(
            SkyException("Sky star frame count must be a nonnegative integer in range"));
    auto const starFrames = static_cast<std::size_t>(*frameCount);
    auto starList = settings.query<StringList>("stars.list");
    if (!starList)
        return std::unexpected(std::move(starList.error()));
    auto hyperStarList = settings.query<StringList>("stars.hyperlist");
    if (!hyperStarList)
        return std::unexpected(std::move(hyperStarList.error()));
    if (starFrames && std::max(starList->size(), hyperStarList->size()) >
                          std::numeric_limits<std::size_t>::max() / starFrames)
        return std::unexpected(SkyException("Sky star texture count is out of range"));

    auto audioLeadIn = [&](String const& key,
                           std::optional<float>& target) -> std::expected<void, StarException> {
        auto lead = settings.get<float>(key);
        if (lead && is_finite(*lead)) {
            target = *lead;
            return {};
        }
        target.reset();
        return root_.logger().warn_exception(Star::format("Skipping sky cue with invalid '{}'",
                                                          key),
                                             lead ? StarException("non-finite lead-in", false)
                                                  : lead.error());
    };
    if (auto result = audioLeadIn("enterHyperspaceAudioLeadIn", numeric.enterHyperspaceAudioLeadIn);
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = audioLeadIn("exitHyperspaceAudioLeadIn", numeric.exitHyperspaceAudioLeadIn);
        !result)
        return std::unexpected(std::move(result.error()));

    auto definition =
        std::make_shared<SkyRenderDefinition const>(std::move(settings), std::move(parameters),
                                                    starFrames, std::move(*starList),
                                                    std::move(*hyperStarList));
    return PreparedSky{std::move(definition), numeric, {}};
}

void Sky::activate_sky_(PreparedSky&& prepared) {
    definition_ = std::move(prepared.definition);
    numericSettings_ = prepared.numericSettings;
    flightPaths_ = std::move(prepared.paths);
    skyParametersUpdated_ = true;
    reset_presentation();
}

}  // namespace Star
