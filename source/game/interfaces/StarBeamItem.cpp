import star.json;
import star.json_schema;
import star.json_codec;
import star.json_extra;
import star.vector;
import star.math_common;
import star.spline;
import star.game_types;
import star.string;
import star.color;
import star.list;
import star.image_processing;
import star.asset_path;
import star.random;
import std;
import star.format;
import star.set;

import star.drawable;
import star.world_geometry;
import star.entity;
import star.particle;
import star.world;
import star.tool_user_entity;
import star.tool_user_item;
import star.beam_item;
import star.assets;
import star.root_base;
import star.root;
import star.image_metadata_database;
import star.item;

import star.line;
namespace Star {

namespace {
std::expected<int, StarException> beam_line_count(float effect, int minimum, int maximum) {
    float low = static_cast<float>(minimum);
    float count = effect * (static_cast<float>(maximum) - low) + low;
    if (!is_finite(count) || count < -0x1p31f || count >= 0x1p31f)
        return std::unexpected(StarException("Beam line count outside integer range"));
    return static_cast<int>(count);
}
}  // namespace

BeamItem::BeamItem(Root& root) : beamRoot_(root) {}

std::expected<void, StarException> BeamItem::initialize_beam(Json config) {
    auto assets = beam_root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto defaults = (*assets)->json("/player.config:beamGunConfig");
    if (!defaults)
        return std::unexpected(std::move(defaults.error()));
    auto overrides = config.object_ref();
    if (!overrides)
        return std::unexpected(std::move(overrides.error()));
    auto merged = defaults->as<JsonObject>();
    if (!merged)
        return std::unexpected(std::move(merged.error()));
    for (auto const& [key, value] : overrides->get())
        (*merged)[key] = value;
    config = Json(std::move(*merged));
    using namespace json_fields;
    constexpr auto IMAGES = json_read_schema(read_required("image", &BeamItem::image),
                                             read_required("endImages", &BeamItem::endImages));
    if (auto read = IMAGES.read_into(config, *this); !read)
        return read;
    endType = EndType::Invalid;
    constexpr auto GEOMETRY =
        json_read_schema(read_required("segmentsPerUnit", &BeamItem::segmentsPerUnit),
                         read_required("nearControlPointElasticity",
                                       &BeamItem::nearControlPointElasticity),
                         read_required("farControlPointElasticity",
                                       &BeamItem::farControlPointElasticity),
                         read_required("nearControlPointDistance",
                                       &BeamItem::nearControlPointDistance),
                         read_required("handPosition", &BeamItem::handPosition),
                         read_required("firePosition", &BeamItem::firePosition));
    if (auto read = GEOMETRY.read_into(config, *this); !read)
        return read;
    range = 1.0f;
    constexpr auto LINE_COUNT = [](Json const& value) {
        return value.as<std::int64_t>().and_then(
            [](std::int64_t count) -> std::expected<int, StarException> {
                if (!std::in_range<int>(count))
                    return std::unexpected(StarException("Beam line count outside integer range"));
                return static_cast<int>(count);
            });
    };
    constexpr auto APPEARANCE =
        json_read_schema(read_required("targetSegmentRun", &BeamItem::targetSegmentRun),
                         read_required("minBeamWidth", &BeamItem::minBeamWidth),
                         read_required("maxBeamWidth", &BeamItem::maxBeamWidth),
                         read_defaulted("beamWidthDev", &BeamItem::beamWidthDev,
                                        [](BeamItem const& beam) {
                                            return (beam.maxBeamWidth - beam.minBeamWidth) / 3;
                                        }),
                         read_required("minBeamJitter", &BeamItem::minBeamJitter),
                         read_required("maxBeamJitter", &BeamItem::maxBeamJitter),
                         read_defaulted("beamJitterDev", &BeamItem::beamJitterDev,
                                        [](BeamItem const& beam) {
                                            return (beam.maxBeamJitter * 2) / 3;
                                        }),
                         read_required("minBeamTrans", &BeamItem::minBeamTrans),
                         read_required("maxBeamTrans", &BeamItem::maxBeamTrans),
                         read_defaulted("beamTransDev", &BeamItem::beamTransDev,
                                        [](BeamItem const& beam) {
                                            return (beam.maxBeamTrans - beam.minBeamTrans) / 3;
                                        }),
                         read_required("minBeamLines", &BeamItem::minBeamLines, LINE_COUNT),
                         read_required("maxBeamLines", &BeamItem::maxBeamLines, LINE_COUNT),
                         read_required("innerBrightnessScale", &BeamItem::innerBrightnessScale),
                         read_required("firstStripeThickness", &BeamItem::firstStripeThickness),
                         read_required("secondStripeThickness", &BeamItem::secondStripeThickness));
    if (auto read = APPEARANCE.read_into(config, *this); !read)
        return read;
    color = Color::PALETTE_WHITE;
    inRangeLastUpdate = false;
    return {};
}

std::expected<void, StarException> BeamItem::init(ToolUserEntity& owner, ToolHand hand) {
    auto initialized = ToolUserItem::init(owner, hand);
    if (!initialized)
        return initialized;
    beamCurve_ = {};
    beamArc_ = {};
    targetDistance_ = 0;
    inRangeLastUpdate = false;
    beamInRange = false;
    beamCanPlace = true;
    lastUpdateColor = color;
    if (!this->initialized())
        return std::unexpected(ItemException(
            "BeamItem::init: Beam Gun not init'd properly, or user not recognized as Tool User."));
    color = owner.favorite_color();
    auto radius = owner.beam_gun_radius();
    if (!radius)
        return std::unexpected(std::move(radius.error()));
    range = *radius;
    return {};
}

std::expected<void, StarException> BeamItem::update(float, FireMode, bool,
                                                    HashSet<MoveControlType> const&) {
    if (!initialized())
        return std::unexpected(ItemException("BeamItem::update: Beam Gun not init'd properly, or "
                                             "user not recognized as Tool User."));
    auto itemOwner = owner();
    if (!itemOwner)
        return std::unexpected(std::move(itemOwner.error()));
    auto itemHand = hand();
    if (!itemHand)
        return std::unexpected(std::move(itemHand.error()));
    auto itemWorld = world();
    if (!itemWorld)
        return std::unexpected(std::move(itemWorld.error()));
    auto& user = itemOwner->get();
    auto origin = user.hand_position(*itemHand, (firePosition - handPosition) / TILE_PIXELS);
    if (!origin)
        return std::unexpected(std::move(origin.error()));
    auto aim = user.aim_position();
    if (!aim)
        return std::unexpected(std::move(aim.error()));
    auto const endpoint = endType == EndType::TileGroup ? aim->round()
                          : endType == EndType::Wire    ? *aim
                                                        : center_of_tile(*aim);
    auto const ownerPosition = user.position();
    auto const dest = itemWorld->get().geometry().diff(endpoint, ownerPosition);
    // The separate owner-to-target range check uses the unwrapped world coordinates.
    targetDistance_ = (endpoint - ownerPosition).magnitude();

    Vec2F farControl, nearControl;
    if (dest.magnitude_squared() < origin->magnitude_squared()) {
        farControl = dest;
        nearControl = *origin;
    } else {
        auto const& far = beamCurve_[2];
        farControl = far + (dest - far) * farControlPointElasticity;
        auto const desired = (dest - *origin) * nearControlPointDistance;
        auto const& near = beamCurve_[1];
        nearControl = user.facing_direction() != get_angle_side(near.angle()).second
                          ? desired
                          : near + (desired - near) * nearControlPointElasticity;
    }

    if (*origin != beamCurve_.origin() || dest != beamCurve_.dest() ||
        nearControl != beamCurve_[1] || farControl != beamCurve_[2]) {
        beamCurve_.origin() = *origin;
        beamCurve_.dest() = dest;
        beamCurve_[1] = nearControl;
        beamCurve_[2] = farControl;
        beamCurve_.sample_arc_lengths(beamArc_);
    }
    return {};
}

std::expected<void, StarException> BeamItem::update_beam_effects(bool visible) {
    beamInRange = false;
    if (!visible || !beam_active() || !initialized()) {
        inRangeLastUpdate = false;
        return {};
    }

    float const curveLength = beamArc_.total_length();
    beamInRange = targetDistance_ <= range && curveLength <= range;
    if (beamInRange) {
        auto canPlace = beam_can_place();
        if (!canPlace)
            return std::unexpected(std::move(canPlace.error()));
        beamCanPlace = *canPlace;
        lastUpdateColor = color;
        if (!beamCanPlace)
            lastUpdateColor.set_hue(0.0f);
        inRangeLastUpdate = true;
        return {};
    }
    if (!std::exchange(inRangeLastUpdate, false))
        return {};

    auto itemOwner = owner();
    if (!itemOwner)
        return std::unexpected(std::move(itemOwner.error()));
    auto const ownerPosition = itemOwner->get().position();
    float const segmentRun = curveLength * targetSegmentRun * 2;
    int const end = static_cast<int>(segmentRun - .5);
    float const divisions = static_cast<float>(static_cast<int>(segmentRun + .5));
    std::size_t cursor = 0;
    List<Particle> beamLeftovers;
    if (end > 1)
        beamLeftovers.reserve(end - 1);
    for (int i = 1; i < end; ++i) {
        float const t =
            beamArc_.parameter_at_length_fraction(static_cast<float>(i) / divisions, cursor);
        Particle beamParticle;
        beamParticle.type = Particle::Type::Ember;
        beamParticle.position = ownerPosition + beamCurve_.point_at(t);
        beamParticle.size = 1.0f;
        Color randomColor = lastUpdateColor;
        auto valueScale = beam_root().random().uniform_float(1, 4);
        if (!valueScale)
            return std::unexpected(std::move(valueScale.error()));
        randomColor.set_value(1 - (1 - randomColor.value()) / *valueScale);
        auto saturationScale = beam_root().random().uniform_float(1, 4);
        if (!saturationScale)
            return std::unexpected(std::move(saturationScale.error()));
        randomColor.set_saturation(randomColor.saturation() / *saturationScale);
        beamParticle.color = randomColor;
        beamParticle.velocity = Vec2F::filled(beam_root().random().uniform_float());
        beamParticle.finalVelocity = Vec2F(0.0f, -20.0f);
        beamParticle.approach = Vec2F(0.0f, 5.0f);
        beamParticle.timeToLive = 0.25f;
        beamParticle.destructionAction = Particle::DestructionAction::Shrink;
        beamParticle.destructionTime = 0.2f;
        beamLeftovers.push_back(std::move(beamParticle));
    }
    // Capture world positions at the producing tick, not at display sampling or
    // a later owner position.
    return itemOwner->get().add_particles(beamLeftovers);
}

bool BeamItem::beam_active() const {
    return true;
}

std::expected<bool, StarException> BeamItem::beam_can_place() const {
    return true;
}

std::expected<List<Drawable>, StarException> BeamItem::non_rotated_drawables() const {
    return beam_drawables();
}

std::expected<float, StarException> BeamItem::get_angle(float angle) {
    if (beamCurve_.dest().magnitude_squared() < beamCurve_.origin().magnitude_squared() ||
        beamCurve_.origin() == beamCurve_[1])
        return angle;
    return get_angle_side(beamCurve_[1].angle()).first;
}

std::expected<List<Drawable>, StarException> BeamItem::drawables() const {
    auto metadata = beam_root().content().get<ImageMetadataDatabase>();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    auto drawable = Drawable::make_image(**metadata, image, 1.0f / TILE_PIXELS, true,
                                         -hand_position() / TILE_PIXELS);
    if (!drawable)
        return std::unexpected(std::move(drawable.error()));
    return List<Drawable>{std::move(*drawable)};
}

Vec2F BeamItem::hand_position() const {
    return handPosition;
}

Vec2F BeamItem::fire_position() const {
    return firePosition;
}

void BeamItem::set_range(float newRange) {
    range = newRange;
}

std::expected<float, StarException> BeamItem::get_appropriate_opacity() const {
    const float rangeEffect = (range - beamArc_.total_length()) / range;

    auto projectOntoRange = [&](float min, float max) { return rangeEffect * (max - min) + min; };
    auto rangeRand = [&](float dev, float min, float max) -> std::expected<float, StarException> {
        auto value =
            beam_root().presentation_random().normal_float(dev, projectOntoRange(min, max));
        if (!value)
            return value;
        return clamp<float>(*value, min, max);
    };

    auto numLines = beam_line_count(rangeEffect, minBeamLines, maxBeamLines);
    if (!numLines)
        return std::unexpected(std::move(numLines.error()));
    auto transparency = rangeRand(beamTransDev, minBeamTrans, maxBeamTrans);
    if (!transparency)
        return transparency;
    float res = 1 - *transparency;
    if (*numLines > 0) {
        for (auto line = 0; line < *numLines - 1; line++) {
            auto nextTransparency = rangeRand(beamTransDev, minBeamTrans, maxBeamTrans);
            if (!nextTransparency)
                return nextTransparency;
            res *= 1 - *nextTransparency;
        }
    }
    return 1 - res;
}

void BeamItem::set_end(EndType type) {
    endType = type;
}

std::expected<List<Drawable>, StarException> BeamItem::beam_drawables() const {
    List<Drawable> res;

    const float curveLength = beamArc_.total_length();
    const float rangeEffect = (range - curveLength) / range;

    auto projectOntoRange = [&](float min, float max) { return rangeEffect * (max - min) + min; };
    auto rangeRand = [&](float dev, float min, float max) -> std::expected<float, StarException> {
        auto value =
            beam_root().presentation_random().normal_float(dev, projectOntoRange(min, max));
        if (!value)
            return value;
        return clamp<float>(*value, min, max);
    };

    if (initialized() && beamInRange) {
        auto numLines = beam_line_count(rangeEffect, minBeamLines, maxBeamLines);
        if (!numLines)
            return std::unexpected(std::move(numLines.error()));
        Color mainColor = lastUpdateColor;

        String endImage = "";
        if (endType != EndType::Invalid) {
            endImage = endImages[static_cast<unsigned>(endType)];
        }

        if (!endImage.empty()) {
            if (!beamCanPlace) {
                ImageOperation op = HueShiftImageOperation::hue_shift_degrees(120);
                endImage = Star::format("{}?{}", endImage, image_operation_to_string(op));
            }
            auto metadata = beam_root().content().get<ImageMetadataDatabase>();
            if (!metadata)
                return std::unexpected(std::move(metadata.error()));
            auto ball = Drawable::make_image(**metadata, endImage, 1.0f / TILE_PIXELS, true,
                                             beamCurve_.dest());
            if (!ball)
                return std::unexpected(std::move(ball.error()));
            Color ballColor = Color::PALETTE_WHITE;
            auto opacity = get_appropriate_opacity();
            if (!opacity)
                return std::unexpected(std::move(opacity.error()));
            ballColor.set_alpha_f(*opacity);
            ball->color = ballColor;
            res.push_back(std::move(*ball));
        }

        float const segmentRun = curveLength * targetSegmentRun;
        int const end = static_cast<int>(segmentRun - .5);
        float const divisions = static_cast<float>(static_cast<int>(segmentRun + .5));
        for (auto line = 0; line < *numLines; line++) {
            auto width = rangeRand(beamWidthDev, minBeamWidth, maxBeamWidth);
            if (!width)
                return std::unexpected(std::move(width.error()));
            float lineThickness = *width;
            auto transparency = rangeRand(beamTransDev, minBeamTrans, maxBeamTrans);
            if (!transparency)
                return std::unexpected(std::move(transparency.error()));
            float beamTransparency = *transparency;
            mainColor.set_alpha_f(mainColor.alpha_f() * beamTransparency);
            Vec2F previousLoc = beamCurve_.origin();  // lines meet at origin and dest.
            Color innerStripe = mainColor;
            innerStripe.set_value(1 - (1 - innerStripe.value()) / innerBrightnessScale);
            innerStripe.set_saturation(innerStripe.saturation() / innerBrightnessScale);
            Color const firstStripe = Color::rgba(innerStripe.to_rgba());
            innerStripe.set_value(1 - (1 - innerStripe.value()) / innerBrightnessScale);
            innerStripe.set_saturation(innerStripe.saturation() / innerBrightnessScale);
            Color const secondStripe = Color::rgba(innerStripe.to_rgba());

            for (int i = 1; i < end; ++i) {
                // The visible stripes are uniform in parameter, not in arc length.
                float const pos = static_cast<float>(i) / divisions;

                auto jitterX = rangeRand(beamJitterDev, -maxBeamJitter, maxBeamJitter);
                if (!jitterX)
                    return std::unexpected(std::move(jitterX.error()));
                auto jitterY = rangeRand(beamJitterDev, -maxBeamJitter, maxBeamJitter);
                if (!jitterY)
                    return std::unexpected(std::move(jitterY.error()));
                Vec2F currentLoc = beamCurve_.point_at(pos) + Vec2F(*jitterX, *jitterY);
                res.push_back(Drawable::make_line(Line2F(previousLoc, currentLoc), lineThickness,
                                                  mainColor, Vec2F()));
                res.push_back(Drawable::make_line(Line2F(previousLoc, currentLoc),
                                                  lineThickness * firstStripeThickness, firstStripe,
                                                  Vec2F()));
                res.push_back(Drawable::make_line(Line2F(previousLoc, currentLoc),
                                                  lineThickness * secondStripeThickness,
                                                  secondStripe, Vec2F()));
                previousLoc = currentLoc;
            }
            res.push_back(Drawable::make_line(Line2F(previousLoc, beamCurve_.dest()), lineThickness,
                                              mainColor, Vec2F()));
            res.push_back(Drawable::make_line(Line2F(previousLoc, beamCurve_.dest()),
                                              lineThickness * firstStripeThickness, firstStripe,
                                              Vec2F()));
            res.push_back(Drawable::make_line(Line2F(previousLoc, beamCurve_.dest()),
                                              lineThickness * secondStripeThickness, secondStripe,
                                              Vec2F()));
        }
    }
    return res;
}

Root& BeamItem::beam_root() const {
    return beamRoot_.get();
}

}  // namespace Star
