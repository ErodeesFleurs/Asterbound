import star.format;
import star.json;
import star.json_extra;
import star.json_fields;
import star.json_diagnostic;
import star.interpolation;
import star.id_map;
import star.line;
import star.poly;
import star.casting;
import star.vector;
import star.data_stream;
import star.game_types;
import star.liquid_types;
import star.strong_typedef;
import star.bi_map;
import star.list;
import star.rpc_promise;
import star.data_stream_extra;
import star.random;
import star.ordered_map;
import star.rect;
import star.thread;
import star.io_device;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.set;
import star.string;

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.tile_damage;
import star.interaction_types;
import star.item_descriptor;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_modification;
import star.lua_root;
import star.force_regions;
import star.world;
import star.physics_entity;
import star.movement_controller;
import star.motion_storage;
import star.performance;
import star.simulation_batches;
import star.asset_source;
import star.assets;
import star.configuration;
import star.root;

import star.math_common;
import star.algorithm;
namespace Star {

std::expected<MovementParameters, StarException> MovementParameters::sensible_defaults(Root& root) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    return sensible_defaults(**assets);
}

std::expected<MovementParameters, StarException>
MovementParameters::sensible_defaults(Assets const& assets) {
    return assets
        .read_json("/default_movement.config",
                   [](Json const& config) -> std::expected<MovementParameters, StarException> {
                       if (config.type() != Json::Type::Object)
                           return std::unexpected(json_diagnostic::leaf(config.object_ptr().error(),
                                                                        config, "object"));
                       return create(config);
                   });
}

MovementParameters::MovementParameters() = default;

std::expected<MovementParameters, StarException> MovementParameters::create(Json const& config) {
    MovementParameters value;
    if (config.is_null())
        return value;

    using namespace json_fields;
    auto read =
        read_fields(config, optional("mass", value.mass),
                    optional("gravityMultiplier", value.gravityMultiplier),
                    optional("liquidBuoyancy", value.liquidBuoyancy),
                    optional("airBuoyancy", value.airBuoyancy),
                    optional("bounceFactor", value.bounceFactor),
                    optional("stopOnFirstBounce", value.stopOnFirstBounce),
                    optional("enableSurfaceSlopeCorrection", value.enableSurfaceSlopeCorrection),
                    optional("slopeSlidingFactor", value.slopeSlidingFactor),
                    optional("maxMovementPerStep", value.maxMovementPerStep),
                    optional("maximumCorrection", value.maximumCorrection),
                    optional("speedLimit", value.speedLimit),
                    optional("discontinuityThreshold", value.discontinuityThreshold),
                    optional("collisionPoly", value.collisionPoly),
                    optional("stickyCollision", value.stickyCollision),
                    optional("stickyForce", value.stickyForce),
                    optional("airFriction", value.airFriction),
                    optional("liquidFriction", value.liquidFriction),
                    optional("groundFriction", value.groundFriction),
                    optional("collisionEnabled", value.collisionEnabled),
                    optional("frictionEnabled", value.frictionEnabled),
                    optional("gravityEnabled", value.gravityEnabled),
                    optional("ignorePlatformCollision", value.ignorePlatformCollision),
                    optional("maximumPlatformCorrection", value.maximumPlatformCorrection),
                    optional("maximumPlatformCorrectionVelocityFactor",
                             value.maximumPlatformCorrectionVelocityFactor),
                    optional("physicsEffectCategories", value.physicsEffectCategories),
                    optional("restDuration", value.restDuration));
    if (!read)
        return std::unexpected(std::move(read.error()));
    return value;
}

namespace {
template <std::copyable T>
void merge_field(std::optional<T>& dest, std::optional<T> const& patch) {
    if (patch)
        dest = patch;
}

void merge_field(std::optional<PolyF>& dest, std::optional<PolyF> const& patch) {
    // Use coordinate bits so even a serialized signed-zero change is retained.
    auto sameVertex = [](Vec2F const& lhs, Vec2F const& rhs) {
        return std::bit_cast<std::uint32_t>(lhs[0]) == std::bit_cast<std::uint32_t>(rhs[0]) &&
               std::bit_cast<std::uint32_t>(lhs[1]) == std::bit_cast<std::uint32_t>(rhs[1]);
    };
    if (patch && (!dest || !std::ranges::equal(*dest, *patch, sameVertex)))
        dest = patch;
}

bool same_category_sequence(StringSet const& lhs, StringSet const& rhs) {
    if (lhs.size() != rhs.size())
        return false;
    auto other = rhs.begin();
    for (auto const& category : lhs) {
        if (category != *other)
            return false;
        ++other;
    }
    return true;
}

void merge_field(std::optional<StringSet>& dest, std::optional<StringSet> const& patch) {
    // JSON and wire serialize the set in iteration order.
    if (patch && (!dest || !same_category_sequence(*dest, *patch)))
        dest = patch;
}

template <std::copyable T>
void merge_field(std::optional<T>& dest, std::optional<T> const& base,
                 std::optional<T> const& patch) {
    dest = patch ? patch : base;
}

template <class T>
concept movement_parameter_source = std::same_as<T, MovementParameters>;

template <movement_parameter_source... Sources>
requires(sizeof...(Sources) == 1 || sizeof...(Sources) == 2)
void merge_fields(MovementParameters& dest, Sources const&... sources) {
    merge_field(dest.mass, sources.mass...);
    merge_field(dest.gravityMultiplier, sources.gravityMultiplier...);
    merge_field(dest.liquidBuoyancy, sources.liquidBuoyancy...);
    merge_field(dest.airBuoyancy, sources.airBuoyancy...);
    merge_field(dest.bounceFactor, sources.bounceFactor...);
    merge_field(dest.stopOnFirstBounce, sources.stopOnFirstBounce...);
    merge_field(dest.enableSurfaceSlopeCorrection, sources.enableSurfaceSlopeCorrection...);
    merge_field(dest.slopeSlidingFactor, sources.slopeSlidingFactor...);
    merge_field(dest.maxMovementPerStep, sources.maxMovementPerStep...);
    merge_field(dest.maximumCorrection, sources.maximumCorrection...);
    merge_field(dest.speedLimit, sources.speedLimit...);
    merge_field(dest.discontinuityThreshold, sources.discontinuityThreshold...);
    merge_field(dest.collisionPoly, sources.collisionPoly...);
    merge_field(dest.stickyCollision, sources.stickyCollision...);
    merge_field(dest.stickyForce, sources.stickyForce...);
    merge_field(dest.airFriction, sources.airFriction...);
    merge_field(dest.liquidFriction, sources.liquidFriction...);
    merge_field(dest.groundFriction, sources.groundFriction...);
    merge_field(dest.collisionEnabled, sources.collisionEnabled...);
    merge_field(dest.frictionEnabled, sources.frictionEnabled...);
    merge_field(dest.gravityEnabled, sources.gravityEnabled...);
    merge_field(dest.ignorePlatformCollision, sources.ignorePlatformCollision...);
    merge_field(dest.maximumPlatformCorrection, sources.maximumPlatformCorrection...);
    merge_field(dest.maximumPlatformCorrectionVelocityFactor,
                sources.maximumPlatformCorrectionVelocityFactor...);
    merge_field(dest.physicsEffectCategories, sources.physicsEffectCategories...);
    merge_field(dest.restDuration, sources.restDuration...);
}
}  // namespace

MovementParameters MovementParameters::merge(MovementParameters const& patch) const {
    MovementParameters merged;
    merge_fields(merged, *this, patch);
    return merged;
}

std::expected<Json, StarException> MovementParameters::to_json() const {
    auto collisionPolyJson = json_from_optional(collisionPoly, json_from_polyf);
    if (!collisionPolyJson)
        return std::unexpected(std::move(collisionPolyJson.error()));
    auto categoriesJson = json_from_optional(physicsEffectCategories, json_from_string_set);
    if (!categoriesJson)
        return std::unexpected(std::move(categoriesJson.error()));

    return JsonObject{{"mass", json_from_optional(mass)},
                      {"gravityMultiplier", json_from_optional(gravityMultiplier)},
                      {"liquidBuoyancy", json_from_optional(liquidBuoyancy)},
                      {"airBuoyancy", json_from_optional(airBuoyancy)},
                      {"stopOnFirstBounce", json_from_optional(stopOnFirstBounce)},
                      {"enableSurfaceSlopeCorrection",
                       json_from_optional(enableSurfaceSlopeCorrection)},
                      {"slopeSlidingFactor", json_from_optional(slopeSlidingFactor)},
                      {"maxMovementPerStep", json_from_optional(maxMovementPerStep)},
                      {"maximumCorrection", json_from_optional(maximumCorrection)},
                      {"speedLimit", json_from_optional(speedLimit)},
                      {"discontinuityThreshold", json_from_optional(discontinuityThreshold)},
                      {"collisionPoly", *collisionPolyJson},
                      {"stickyCollision", json_from_optional(stickyCollision)},
                      {"stickyForce", json_from_optional(stickyForce)},
                      {"airFriction", json_from_optional(airFriction)},
                      {"liquidFriction", json_from_optional(liquidFriction)},
                      {"groundFriction", json_from_optional(groundFriction)},
                      {"collisionEnabled", json_from_optional(collisionEnabled)},
                      {"frictionEnabled", json_from_optional(frictionEnabled)},
                      {"gravityEnabled", json_from_optional(gravityEnabled)},
                      {"ignorePlatformCollision", json_from_optional(ignorePlatformCollision)},
                      {"maximumPlatformCorrection", json_from_optional(maximumPlatformCorrection)},
                      {"maximumPlatformCorrectionVelocityFactor",
                       json_from_optional(maximumPlatformCorrectionVelocityFactor)},
                      {"physicsEffectCategories", *categoriesJson},
                      {"restDuration", json_from_optional(restDuration)}};
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, MovementParameters& movementParameters) {
    if (auto result = ds.read(movementParameters.mass); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.read(movementParameters.gravityMultiplier); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.read(movementParameters.liquidBuoyancy); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.read(movementParameters.airBuoyancy); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.read(movementParameters.stopOnFirstBounce); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.read(movementParameters.enableSurfaceSlopeCorrection); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.read(movementParameters.slopeSlidingFactor); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.read(movementParameters.maxMovementPerStep); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.read(movementParameters.maximumCorrection); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.read(movementParameters.speedLimit); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.read(movementParameters.discontinuityThreshold); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.read(movementParameters.collisionPoly); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.read(movementParameters.stickyCollision); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.read(movementParameters.stickyForce); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.read(movementParameters.airFriction); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.read(movementParameters.liquidFriction); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.read(movementParameters.groundFriction); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.read(movementParameters.collisionEnabled); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.read(movementParameters.frictionEnabled); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.read(movementParameters.gravityEnabled); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.read(movementParameters.ignorePlatformCollision); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.read(movementParameters.maximumPlatformCorrection); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.read(movementParameters.maximumPlatformCorrectionVelocityFactor); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.read(movementParameters.physicsEffectCategories); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.read(movementParameters.restDuration); !result)
        return std::unexpected(std::move(result.error()));

    return std::ref(ds);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, MovementParameters const& movementParameters) {
    if (auto result = ds.write(movementParameters.mass); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(movementParameters.gravityMultiplier); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(movementParameters.liquidBuoyancy); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(movementParameters.airBuoyancy); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(movementParameters.stopOnFirstBounce); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(movementParameters.enableSurfaceSlopeCorrection); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(movementParameters.slopeSlidingFactor); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(movementParameters.maxMovementPerStep); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(movementParameters.maximumCorrection); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(movementParameters.speedLimit); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(movementParameters.discontinuityThreshold); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(movementParameters.collisionPoly); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(movementParameters.stickyCollision); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(movementParameters.stickyForce); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(movementParameters.airFriction); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(movementParameters.liquidFriction); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(movementParameters.groundFriction); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(movementParameters.collisionEnabled); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(movementParameters.frictionEnabled); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(movementParameters.gravityEnabled); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(movementParameters.ignorePlatformCollision); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(movementParameters.maximumPlatformCorrection); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(movementParameters.maximumPlatformCorrectionVelocityFactor); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(movementParameters.physicsEffectCategories); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(movementParameters.restDuration); !result)
        return std::unexpected(std::move(result.error()));

    return std::ref(ds);
}

MovementController::MovementController(Root& root) : root_(root) {
    resting_ = false;

    timeStep_ = root.timing().time_step();

    xPosition_.set_fixed_point_base(0.0125f);
    yPosition_.set_fixed_point_base(0.0125f);
    xVelocity_.set_fixed_point_base(0.00625f);
    yVelocity_.set_fixed_point_base(0.00625f);
    rotation_.set_fixed_point_base(0.01f);
    xRelativeSurfaceMovingCollisionPosition_.set_fixed_point_base(0.0125f);
    yRelativeSurfaceMovingCollisionPosition_.set_fixed_point_base(0.0125f);

    xVelocity_.set_interpolator(lerp<float, float>);
    yVelocity_.set_interpolator(lerp<float, float>);
    rotation_.set_interpolator(angle_lerp<float, float>);
    xRelativeSurfaceMovingCollisionPosition_.set_interpolator(lerp<float, float>);
    yRelativeSurfaceMovingCollisionPosition_.set_interpolator(lerp<float, float>);

    world_.reset();
}

std::expected<std::shared_ptr<MovementController>, StarException>
MovementController::create(Root& root, MovementParameters const& parameters) {
    struct MakeShared final : MovementController {
        explicit MakeShared(Root& root) : MovementController(root) {}
    };
    auto controller = std::make_shared<MakeShared>(root);
    auto initialized = controller->initialize(parameters);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return controller;
}

std::expected<void, StarException>
MovementController::initialize(MovementParameters const& parameters) {
    if (auto result = initialize_net_fields_(); !result)
        return result;
    return reset_parameters(parameters);
}

std::expected<std::shared_ptr<MovementController>, StarException>
MovementController::from_template(Root& root,
                                  std::shared_ptr<MovementParameters const> parameters) {
    if (auto result = validate_parameters_(*parameters); !result)
        return std::unexpected(std::move(result.error()));
    struct MakeShared final : MovementController {
        explicit MakeShared(Root& root) : MovementController(root) {}
    };
    auto controller = std::make_shared<MakeShared>(root);
    if (auto result = controller->initialize_net_fields_(); !result)
        return std::unexpected(std::move(result.error()));
    controller->parameters_ = std::move(parameters);
    controller->update_parameters_(true);
    return controller;
}

std::expected<void, StarException> MovementController::initialize_net_fields_() {
    if (auto result = add_net_element(collisionPoly_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = add_net_element(mass_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = add_net_element(xPosition_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = add_net_element(yPosition_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = add_net_element(xVelocity_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = add_net_element(yVelocity_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = add_net_element(rotation_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = add_net_element(colliding_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = add_net_element(collisionStuck_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = add_net_element(nullColliding_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = add_net_element(stickingDirection_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = add_net_element(onGround_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = add_net_element(zeroG_); !result)
        return std::unexpected(std::move(result.error()));

    if (auto result = add_net_element(surfaceMovingCollision_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = add_net_element(xRelativeSurfaceMovingCollisionPosition_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = add_net_element(yRelativeSurfaceMovingCollisionPosition_); !result)
        return std::unexpected(std::move(result.error()));

    return {};
}

MovementParameters const& MovementController::parameters() const {
    if (parameters_.index() == 0)
        return std::get<0>(parameters_);
    return *std::get<1>(parameters_);
}

std::expected<void, StarException>
MovementController::apply_parameters(MovementParameters const& parameters) {
    // An engaged mass marks a set that has already passed full validation.
    auto const& current = this->parameters();
    if (!current.mass) {
        if (auto validated = validate_parameters_(parameters); !validated)
            return validated;
        auto complete = parameters;
        parameters_ = std::move(complete);
        update_parameters_(true);
        return {};
    }
    bool const refreshInterpolators =
        parameters.discontinuityThreshold &&
        current.discontinuityThreshold != parameters.discontinuityThreshold;
    if (parameters_.index() == 1) {
        auto merged = current.merge(parameters);
        parameters_ = std::move(merged);
    } else {
        merge_fields(std::get<0>(parameters_), parameters);
    }
    update_parameters_(refreshInterpolators);
    return {};
}

void MovementController::apply_body_parameters(MovementParameters const& scalars,
                                               std::optional<PolyF> const& shape,
                                               std::optional<StringSet> const& categories) {
    auto& settings = std::get<MovementParameters>(parameters_);
    merge_fields(settings, scalars);
    merge_field(settings.collisionPoly, shape);
    merge_field(settings.physicsEffectCategories, categories);
    update_parameters_(false);
}

std::expected<void, StarException>
MovementController::reset_parameters(MovementParameters const& parameters) {
    auto defaults = MovementParameters::sensible_defaults(root_);
    if (!defaults)
        return std::unexpected(std::move(defaults.error()));
    merge_fields(*defaults, parameters);
    if (auto validated = validate_parameters_(*defaults); !validated)
        return validated;
    auto const& current = this->parameters();
    bool const refreshInterpolators =
        !current.mass || current.discontinuityThreshold != defaults->discontinuityThreshold;
    parameters_ = std::move(*defaults);
    update_parameters_(refreshInterpolators);
    return {};
}

Root& MovementController::root() const {
    return root_;
}

Json MovementController::store_state() const {
    return JsonObject{{"position", json_from_vec2f(position())},
                      {"velocity", json_from_vec2f(velocity())},
                      {"rotation", rotation()}};
}

std::expected<void, StarException> MovementController::load_state(Json const& state) {
    auto positionValue = state.get<Vec2F>("position");
    if (!positionValue)
        return std::unexpected(std::move(positionValue.error()));
    auto velocityValue = state.get<Vec2F>("velocity");
    if (!velocityValue)
        return std::unexpected(std::move(velocityValue.error()));
    auto rotationValue = state.get<float>("rotation");
    if (!rotationValue)
        return std::unexpected(std::move(rotationValue.error()));
    set_position(*positionValue);
    set_velocity(*velocityValue);
    set_rotation(*rotationValue);
    return {};
}

float MovementController::mass() const {
    return mass_.get();
}

PolyF const& MovementController::collision_poly() const {
    return collisionPoly_.get();
}

void MovementController::set_collision_poly(PolyF const& poly) {
    if (collisionPoly_.get() != poly) {
        resting_ = false;
        collisionPoly_.push(poly);
    }
}

Vec2F MovementController::position() const {
    return motion_.pair_<MotionScalar::X, MotionScalar::Y>();
}

float MovementController::x_position() const {
    return xPosition_.get();
}

float MovementController::y_position() const {
    return yPosition_.get();
}

Vec2F MovementController::velocity() const {
    return motion_.pair_<MotionScalar::Vx, MotionScalar::Vy>();
}

float MovementController::x_velocity() const {
    return xVelocity_.get();
}

float MovementController::y_velocity() const {
    return yVelocity_.get();
}

float MovementController::rotation() const {
    return rotation_.get();
}

PolyF MovementController::collision_body() const {
    auto poly = collision_poly();
    poly.rotate(rotation());
    poly.translate(position());
    return poly;
}

RectF MovementController::local_bound_box() const {
    return motion_.local_bounds_(rotation());
}

RectF MovementController::collision_bound_box() const {
    auto bounds = local_bound_box();
    return collision_poly().empty() ? bounds : bounds.translated(position());
}

bool MovementController::is_colliding() const {
    return colliding_.get();
}

bool MovementController::is_null_colliding() const {
    return nullColliding_.get();
}

bool MovementController::is_collision_stuck() const {
    return collisionStuck_.get();
}

std::optional<float> MovementController::sticking_direction() const {
    return stickingDirection_.get();
}

float MovementController::liquid_percentage() const {
    return environment_.liquid.level;
}

LiquidId MovementController::liquid_id() const {
    return environment_.liquid.liquid;
}

bool MovementController::on_ground() const {
    return onGround_.get();
}

bool MovementController::zero_g() const {
    return zeroG_.get();
}

bool MovementController::at_world_limit(bool bottomOnly) const {
    if (world_) {
        if (!collision_poly().empty()) {
            auto bounds = collision_bound_box();
            return bounds.y_min() <= 0 ||
                   (!bottomOnly && bounds.y_max() >= world_->get().geometry().height());
        } else {
            return y_position() <= 0 ||
                   (!bottomOnly && y_position() >= world_->get().geometry().height());
        }
    }
    return false;
}

void MovementController::set_position(Vec2F position) {
    if (world_)
        position = world_->get().geometry().limit(position);

    publish_position_(position);
}

Vec2F MovementController::publish_position_(Vec2F position) {
    auto current = MovementController::position();
    bool xChanged = position[0] != current[0];
    bool yChanged = position[1] != current[1];
    if (!xChanged && !yChanged)
        return current;
    resting_ = false;
    // Keep quantization and interpolation inside the network fields.
    if (xChanged)
        xPosition_.set(position[0]);
    if (yChanged)
        yPosition_.set(position[1]);
    // Equal zeros retain the sign already stored in the network field.
    return {xChanged ? position[0] : current[0], yChanged ? position[1] : current[1]};
}

void MovementController::set_x_position(float xPosition) {
    set_position({xPosition, y_position()});
}

void MovementController::set_y_position(float yPosition) {
    set_position({x_position(), yPosition});
}

void MovementController::translate(Vec2F const& direction) {
    set_position(position() + direction);
}

void MovementController::set_velocity(Vec2F vel) {
    publish_velocity_(velocity(), vel);
}

void MovementController::publish_velocity_(Vec2F current, Vec2F vel) {
    auto limit = motion_.scalar_(MotionScalar::SpeedLimit);
    if (vel.magnitude() > limit) {
        vel.normalize();
        vel *= limit;
    }

    // Coasting projectiles still need the current speed limit, but neither
    // network field changes if the clamped velocity is already installed.
    if (current == vel)
        return;
    if ((current - vel).magnitude() > 0.0001)
        resting_ = false;

    if (current[0] != vel[0])
        xVelocity_.set(vel[0]);
    if (current[1] != vel[1])
        yVelocity_.set(vel[1]);
}

void MovementController::set_x_velocity(float xVelocity) {
    set_velocity({xVelocity, y_velocity()});
}

void MovementController::set_y_velocity(float yVelocity) {
    set_velocity({x_velocity(), yVelocity});
}

void MovementController::add_momentum(Vec2F const& momentum) {
    set_velocity(velocity() + momentum / mass());
}

void MovementController::set_rotation(float rotation) {
    resting_ = false;

    rotation_.set(rotation);
}

void MovementController::rotate(float rotationRate) {
    if (rotationRate == 0.0)
        return;

    resting_ = false;
    rotation_.set(std::fmod(rotation() + rotationRate * timeStep_, 2 * std::numbers::pi));
}

void MovementController::accelerate(Vec2F const& acceleration) {
    set_velocity(velocity() + acceleration * timeStep_);
}

void MovementController::accelerate_projectile_(float acceleration) {
    auto current = velocity();
    auto publish = [&](Vec2F target) { publish_velocity_(current, target); };
    if (acceleration == 0 && is_finite(timeStep_) && is_finite(current[0]) &&
        is_finite(current[1])) {
        // A lowered speed limit still applies to coasting shots.
        publish(current);
    } else if (!motion_.apply_flight_velocity_(timeStep_, publish)) {
        publish(current + (current.normalized() * acceleration) * timeStep_);
    }
}

void MovementController::force(Vec2F const& force) {
    set_velocity(velocity() + force / mass() * timeStep_);
}

void MovementController::approach_velocity(Vec2F const& targetVelocity, float maxControlForce) {
    // Instead of applying the force directly, work backwards and figure out the
    // maximum acceleration that could be achieved by the current control force,
    // and maximize the change in velocity based on that.

    Vec2F diff = targetVelocity - velocity();
    float diffMagnitude = vmag(diff);

    if (diffMagnitude == 0.0f)
        return;

    float maximumAcceleration = maxControlForce / mass() * timeStep_;
    float clampedMagnitude = clamp(diffMagnitude, 0.0f, maximumAcceleration);

    set_velocity(velocity() + diff * (clampedMagnitude / diffMagnitude));
}

void MovementController::approach_velocity_along_angle(float angle, float targetVelocity,
                                                       float maxControlForce, bool positiveOnly) {
    // Same strategy as approach_velocity, work backwards to figure out the
    // maximum acceleration and apply that.

    // Project the current velocity along the axis normal, the velocity
    // difference is the difference between the target_velocity and this
    // projection.

    Vec2F axis = Vec2F::with_angle(angle, 1.0f);

    float velocityAlongAxis = velocity() * axis;
    float diff = targetVelocity - velocityAlongAxis;
    if (diff == 0.0f)
        return;
    if (positiveOnly && diff < 0)
        return;

    float maximumAcceleration = maxControlForce / mass() * timeStep_;

    float diffMagnitude = std::fabs(diff);
    float clampedMagnitude = clamp(diffMagnitude, 0.0f, maximumAcceleration);

    set_velocity(velocity() + axis * diff * (clampedMagnitude / diffMagnitude));
}

void MovementController::approach_x_velocity(float targetXVelocity, float maxControlForce) {
    approach_velocity_along_angle(0.0f, targetXVelocity, maxControlForce, false);
}

void MovementController::approach_y_velocity(float targetYVelocity, float maxControlForce) {
    approach_velocity_along_angle(std::numbers::pi / 2, targetYVelocity, maxControlForce, false);
}

void MovementController::init(World& world) {
    world_ = std::ref(world);
    set_position(position());
    update_position_interpolators_();
}

void MovementController::uninit() {
    world_.reset();
    update_position_interpolators_();
}

void MovementController::set_timestep(float dt) {
    timeStep_ = dt;
}

namespace {
std::expected<std::optional<Vec2F>, StarException>
surface_position(World& world, std::optional<MovingCollisionId> const& id) {
    if (id) {
        if (auto entity = world.get<PhysicsEntity>(id->physicsEntityId)) {
            auto collision = entity->moving_collision(id->collisionIndex);
            if (!collision)
                return std::unexpected(std::move(collision.error()));
            if (*collision)
                return (*collision)->position;
        }
    }
    return {};
}
}  // namespace

std::expected<void, StarException> MovementController::tick_master(float dt) {
    auto activeWorld = world();
    if (!activeWorld)
        return std::unexpected(std::move(activeWorld.error()));
    World& worldRef = activeWorld->get();
    set_timestep(dt);

    bool zeroGravity = !motion_.flag_(MotionFlag::GravityEnabled) ||
                       motion_.scalar_(MotionScalar::GravityMultiplier) == 0;
    if (!zeroGravity) {
        auto gravityValue = worldRef.gravity(position());
        if (!gravityValue)
            return std::unexpected(std::move(gravityValue.error()));
        zeroGravity = *gravityValue == 0;
    }
    // Publishing a contact flag advances the revision, but does not change
    // kinematics. Take the free-flight plan before this owner's own write.
    // A platform lookup can invoke entity code, so validate those rows later.
    auto previousSurfaceId = surfaceMovingCollision_.get();
    // A resting row without a platform cannot integrate or acquire a surface
    // this turn. Still sample liquid, gravity and force regions below.
    bool const stationary = !previousSurfaceId && resting_ && restTicks_ > 0;
    auto const geometry = stationary ? WorldGeometry{} : worldRef.geometry();
    auto const initialVelocity = stationary ? Vec2F{} : velocity();
    auto predicted = !previousSurfaceId && !stationary
                         ? motion_.prediction_(dt, geometry, initialVelocity)
                         : std::nullopt;
    // Snapshot values, never references into a pool which callbacks can
    // repack. Live gravity and immersion remain authoritative at commit.
    auto passive = predicted && (!zeroGravity || *parameters().frictionEnabled) ? motion_.passive_()
                                                                                : std::nullopt;
    // Read the packed row, not the scattered network field adapters. Only
    // transitions need to touch interpolation queues and replication versions.
    if (motion_.flag_(MotionFlag::ZeroG) != zeroGravity)
        zeroG_.push(zeroGravity);

    auto clearContacts = [&] {
        auto contacts = motion_.contacts_();
        if (contacts.colliding)
            colliding_.push(false);
        if (contacts.stuck)
            collisionStuck_.push(false);
        if (contacts.nullColliding)
            nullColliding_.push(false);
        stickingDirection_.set({});
        if (contacts.grounded)
            onGround_.push(false);
    };

    auto effectiveGravity = [&](float gravity) {
        return MotionStorage::Sample{gravity, environment_.liquid.level}
            .effective_gravity(motion_.scalar_(MotionScalar::GravityMultiplier),
                               *parameters().liquidBuoyancy, *parameters().airBuoyancy);
    };
    auto tryRest = [&](float movement, float gravity) {
        if (movement * gravity <= 0.0 && std::abs(movement + environment_.correction[1]) < 0.0001) {
            resting_ = true;
            restTicks_ = parameters().restDuration.value_or(0);
        }
    };

    // A staged free trajectory already includes all substeps. Only the owner
    // may publish fields and sample the world at the resulting position.
    auto environmentBounds = [&](Vec2F pos) {
        return collision_poly().empty() ? RectF(pos, pos) : local_bound_box().translated(pos);
    };
    auto commitFlight = [&](Vec2F target) -> std::expected<void, StarException> {
        resting_ = false;
        environment_.begin_integration();
        auto publish = [&] {
            auto pos = publish_position_(target);
            clearContacts();
            return pos;
        };
        Vec2F pos;
        static thread_local std::uint32_t sequence = 0;
        if (performance::ENABLED && sequence++ % 2053 == 0) [[unlikely]] {
            performance::Span timing(performance::Metric::FlightPublish);
            pos = publish();
        } else {
            pos = publish();
        }
        auto bounds = environmentBounds(pos);
        if (auto result = environment_.sample_liquid(worldRef, pos, bounds); !result)
            return result;
        surfaceMovingCollisionPosition_ = {};
        environment_.surfaceVelocity = {};
        auto movement = initialVelocity * dt;
        if (std::abs(movement[0]) < 0.0001) {
            // Even zero-G controllers consult live gravity for the rest
            // transition. Preserve its error boundary after liquid publication.
            auto gravity = worldRef.gravity(pos);
            if (!gravity)
                return std::unexpected(std::move(gravity.error()));
            tryRest(movement[1], effectiveGravity(*gravity));
        }
        return apply_force_regions_(worldRef, pos, bounds);
    };
    if (predicted && zeroGravity && !*parameters().frictionEnabled &&
        std::holds_alternative<Vec2F>(predicted->path) &&
        initialVelocity.magnitude() <= motion_.scalar_(MotionScalar::SpeedLimit)) {
        motion_.record_direct_commit_(initialVelocity != Vec2F{});
        return commitFlight(std::get<Vec2F>(predicted->path));
    }

    auto previousSurfacePos = surface_position(worldRef, previousSurfaceId);
    if (!previousSurfacePos)
        return std::unexpected(std::move(previousSurfacePos.error()));
    Vec2F carriedVelocity;
    if (*previousSurfacePos) {
        auto surfaceDelta = geometry.diff(**previousSurfacePos, surfaceMovingCollisionPosition_);
        set_position(position() + surfaceDelta);
        if (dt == 0.0f) {
            // A zero-time update can sync the anchor but cannot measure velocity.
            carriedVelocity = environment_.surfaceVelocity;
        } else {
            carriedVelocity = surfaceDelta / dt;
            set_velocity(velocity() - environment_.surfaceVelocity + carriedVelocity);
        }
    }

    if (resting_) {
        if (restTicks_ <= 0)
            resting_ = false;
        else
            --restTicks_;
    }

    // Skip integration and collision checks when resting.
    Vec2F relativeVelocity = resting_ ? Vec2F() : previousSurfaceId ? velocity() : initialVelocity;
    Vec2F originalMovement = relativeVelocity * dt;
    relativeVelocity -= carriedVelocity;

    if (previousSurfaceId && !*previousSurfacePos && !resting_)
        predicted = motion_.prediction_(dt, geometry, relativeVelocity);
    unsigned steps = 0;
    if (predicted) {
        steps = predicted->steps;
    } else if (!resting_) {
        steps = 1;
        float maxMovementPerStep = motion_.scalar_(MotionScalar::MaxStep);
        if (maxMovementPerStep > 0.0f) {
            float stepCount = std::floor(vmag(relativeVelocity) * dt / maxMovementPerStep) + 1;
            if (!is_finite(stepCount) || stepCount < 1 ||
                static_cast<double>(stepCount) > std::numeric_limits<unsigned>::max())
                return std::unexpected(
                    MovementControllerException("Movement substep count is out of range"));
            steps = static_cast<unsigned>(stepCount);
        }
    }

    // Small worlds skip planning. A single free step needs no platform
    // reconciliation or velocity writeback. Count only staged commits above.
    if (!predicted && steps == 1 && !previousSurfaceId && zeroGravity &&
        !motion_.flag_(MotionFlag::CollisionEnabled) && !*parameters().frictionEnabled &&
        motion_.native_flight_() &&
        initialVelocity.magnitude() <= motion_.scalar_(MotionScalar::SpeedLimit))
        return commitFlight(geometry.limit(position() + originalMovement));

    environment_.begin_integration();
    std::optional<MovingCollisionId> currentSurfaceId;
    float stepDt = steps ? dt / steps : 0.0f;
    bool checkCollision =
        steps && motion_.flag_(MotionFlag::CollisionEnabled) && !collision_poly().empty();
    for (unsigned i = 0; i < steps; ++i) {
        Vec2F movement = i == 0 && predicted ? predicted->movement : relativeVelocity * stepDt;

        if (!checkCollision) {
            bool integrated = predicted && std::holds_alternative<Vec2F>(predicted->path);
            publish_position_(integrated ? std::get<Vec2F>(predicted->path)
                                         : geometry.limit(position() + movement));
            clearContacts();
            if (integrated)
                break;
        } else {
            float maximumCorrection = *parameters().maximumCorrection;
            RectF queryBounds;
            if (i == 0 && predicted && std::holds_alternative<RectF>(predicted->path)) {
                queryBounds = std::get<RectF>(predicted->path);
            } else {
                queryBounds = collision_bound_box().padded(maximumCorrection);
                queryBounds.combine(queryBounds.translated(movement));
            }
            // No revision covers both terrain and live moving shapes. Reuse geometry
            // only within this query, even when two substeps have identical bounds.
            // A nested query may detach this controller, prepare another
            // turn, or change its motion while keeping the same registration.
            auto islandStamp = [&]() -> std::optional<std::pair<std::uint64_t, std::uint64_t>> {
                if (i || !predicted || !motion_.islandCandidate_ || !motion_.bound())
                    return {};
                auto const& [storage, row] = std::get<MotionRow::Bound>(motion_.location_);
                return std::pair{storage.preparation_, storage.revisions_[row].version};
            };
            auto stamp = islandStamp();
            if (auto query = query_collisions_(queryBounds); !query)
                return std::unexpected(std::move(query.error()));
            if (motion_.native_flight_()) {
                bool eligible =
                    !workingCollisions_.empty() && workingCollisions_.size() <= ISLAND_LIMIT;
                motion_.set_island_candidate_(
                    eligible && std::ranges::all_of(workingCollisions_, [](auto const& cp) {
                        return !cp.movingCollisionId && cp.collisionKind == CollisionKind::Block;
                    }));
            }
            CollisionResult result{movement,           Vec2F(), {}, false, false, Vec2F(1, 0),
                                   CollisionKind::None};
            float velocityMagnitude = 0;
            if (!workingCollisions_.empty()) {
                auto body = collision_body();
                velocityMagnitude = vmag(relativeVelocity);
                bool slope = *parameters().enableSurfaceSlopeCorrection && !zero_g();
                auto staged = stamp && !slope && stamp == islandStamp()
                                  ? take_island_(body, movement, stepDt, maximumCorrection)
                                  : std::nullopt;
                if (staged) {
                    result = *staged;
                    if (motion_.bound())
                        ++std::get<MotionRow::Bound>(motion_.location_).storage.acceptedIslands_;
                } else {
                    bool ignorePlatforms =
                        *parameters().ignorePlatformCollision || relativeVelocity[1] > 0;
                    float maximumPlatformCorrection =
                        *parameters().maximumPlatformCorrection +
                        *parameters().maximumPlatformCorrectionVelocityFactor * velocityMagnitude;
                    auto center = workingCollisions_.size() > 1 ? body.center() : Vec2F{};
                    auto resolved =
                        collision_move_(workingCollisions_, body, movement, ignorePlatforms, slope,
                                        maximumCorrection, maximumPlatformCorrection, center, stepDt,
                                        root_.simulation_batches().shared_world(), collisionWorkspace_);
                    if (!resolved)
                        return std::unexpected(std::move(resolved.error()));
                    result = *resolved;
                }
            }

            set_position(position() + result.movement);

            if (result.collisionKind == CollisionKind::Null) {
                nullColliding_.set(true);
                break;
            } else {
                nullColliding_.set(false);
            }

            Vec2F correction = result.correction;

            environment_.slope = result.groundSlope;
            currentSurfaceId = result.surfaceMovingCollisionId;
            environment_.correction += correction;
            colliding_.set(correction != Vec2F() || result.isStuck);
            onGround_.set(!zero_g() && result.onGround);
            collisionStuck_.set(result.isStuck);

            // If we have collided, apply either sticky or normal (bouncing) collision physics
            if (correction != Vec2F()) {
                if ((*parameters().stickyCollision) &&
                    result.collisionKind != CollisionKind::Slippery) {
                    // When sticking, cancel all velocity and apply sticky_force in the
                    // opposite of the direction of collision correction.
                    Vec2F normCorrection = vnorm(correction);
                    relativeVelocity =
                        -normCorrection * *parameters().stickyForce / mass() * stepDt;
                    stickingDirection_.set(-normCorrection.angle());
                    break;
                } else {
                    stickingDirection_.set({});

                    if (*parameters().bounceFactor != 0.0f) {
                        if (!(velocityMagnitude > 0.0f))
                            continue;
                        Vec2F velocityDirection = relativeVelocity / velocityMagnitude;
                        Vec2F correctionDirection = correction / vmag(correction);
                        Vec2F adjustment =
                            correctionDirection *
                            (velocityMagnitude * (correctionDirection * -velocityDirection));
                        relativeVelocity += adjustment + *parameters().bounceFactor * adjustment;
                        if ((*parameters().stopOnFirstBounce)) {
                            // When bouncing, stop integrating at the moment of bounce.  This
                            // prevents the frame of contact from being missed due to multiple
                            // iterations per frame.
                            break;
                        }
                    } else if (dt != 0.0f) {
                        // Only adjust the velocity to the extent that the collision was
                        // caused by the velocity in each axis, to eliminate collision
                        // induced velocity in a platformery way (each axis considered
                        // independently).

                        if (relativeVelocity[0] < 0 && correction[0] > 0)
                            relativeVelocity[0] =
                                std::min(0.0f, relativeVelocity[0] + correction[0] / dt);
                        else if (relativeVelocity[0] > 0 && correction[0] < 0)
                            relativeVelocity[0] =
                                std::max(0.0f, relativeVelocity[0] + correction[0] / dt);

                        if (relativeVelocity[1] < 0 && correction[1] > 0)
                            relativeVelocity[1] =
                                std::min(0.0f, relativeVelocity[1] + correction[1] / dt);
                        else if (relativeVelocity[1] > 0 && correction[1] < 0)
                            relativeVelocity[1] =
                                std::max(0.0f, relativeVelocity[1] + correction[1] / dt);
                    }
                }
            }
        }
    }

    if (!colliding_.get())
        stickingDirection_.set({});

    // Keep the velocity inherited from the previous platform even if we no
    // longer use that platform as the frame of reference for ground friction.
    Vec2F newVelocity = relativeVelocity + carriedVelocity;
    auto const finalPos = position();
    auto const finalBounds = environmentBounds(finalPos);
    if (auto result = environment_.sample_liquid(worldRef, finalPos, finalBounds); !result)
        return std::unexpected(std::move(result.error()));

    auto currentSurfacePos = surface_position(worldRef, currentSurfaceId);
    if (!currentSurfacePos)
        return std::unexpected(std::move(currentSurfacePos.error()));
    surfaceMovingCollisionPosition_ = currentSurfacePos->value_or(Vec2F());
    environment_.surfaceVelocity = {};
    if (*currentSurfacePos) {
        if (*previousSurfacePos && *previousSurfaceId == *currentSurfaceId)
            environment_.surfaceVelocity = carriedVelocity;
        xRelativeSurfaceMovingCollisionPosition_.set(
            geometry.diff(x_position(), surfaceMovingCollisionPosition_[0]));
        yRelativeSurfaceMovingCollisionPosition_.set(y_position() -
                                                     surfaceMovingCollisionPosition_[1]);
    } else {
        currentSurfaceId.reset();
    }
    surfaceMovingCollision_.set(currentSurfaceId);

    auto same = [](float a, float b) {
        return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
    };
    if (passive && (passive->position != finalPos ||
                    !same(passive->input.immersion, environment_.liquid.level)))
        passive.reset();
    auto calculateFinalGravity = [&]() -> std::expected<float, StarException> {
        auto gravityValue = worldRef.gravity(finalPos);
        if (!gravityValue)
            return std::unexpected(std::move(gravityValue.error()));
        if (passive && same(passive->input.gravity, *gravityValue))
            return passive->gravity;
        return effectiveGravity(*gravityValue);
    };
    std::optional<float> finalGravity;

    // In order to make control work accurately, passive forces need to be
    // applied to velocity *after* integrating.  This prevents control from
    // having to account for one timestep of passive forces in order to result
    // in the correct controlled movement.
    if (!zero_g() && !sticking_direction()) {
        auto gravity = calculateFinalGravity();
        if (!gravity)
            return std::unexpected(std::move(gravity.error()));
        finalGravity = *gravity;
        newVelocity += environment_.gravity_delta(*finalGravity, dt, on_ground(),
                                                  *parameters().slopeSlidingFactor);
    }

    // If original movement was entirely (almost) in the direction of gravity
    // and was entirely (almost) cancelled by collision correction, put the
    // entity into rest for rest_duration
    if (!resting_ && !sticking_direction() && std::abs(originalMovement[0]) < 0.0001) {
        if (!finalGravity) {
            auto gravity = calculateFinalGravity();
            if (!gravity)
                return std::unexpected(std::move(gravity.error()));
            finalGravity = *gravity;
        }
        tryRest(originalMovement[1], *finalGravity);
    }

    if (*parameters().frictionEnabled)
        newVelocity =
            environment_.apply_drag(newVelocity, parameters(), mass(), dt, on_ground(),
                                    passive ? std::optional{passive->friction} : std::nullopt);

    set_velocity(newVelocity);
    return apply_force_regions_(worldRef, finalPos, finalBounds);
}

std::expected<void, StarException> MovementController::tick_slave(float dt) {
    auto activeWorld = world();
    if (!activeWorld)
        return std::unexpected(std::move(activeWorld.error()));
    World& worldRef = activeWorld->get();
    set_timestep(dt);
    auto surfacePos = surface_position(worldRef, surfaceMovingCollision_.get());
    if (!surfacePos)
        return std::unexpected(std::move(surfacePos.error()));
    if (*surfacePos) {
        xPosition_.set(xRelativeSurfaceMovingCollisionPosition_.get() + (**surfacePos)[0]);
        yPosition_.set(yRelativeSurfaceMovingCollisionPosition_.get() + (**surfacePos)[1]);
    }

    return environment_.sample_liquid(worldRef, position(), collision_bound_box());
}

void MovementController::set_ignore_physics_entities(Set<EntityId> ignorePhysicsEntities) {
    ignorePhysicsEntities_ = std::move(ignorePhysicsEntities);
}

std::expected<void, StarException>
MovementController::for_each_moving_collision(RectF const& region,
                                              MovingCollisionCallback const& callback) {
    auto activeWorld = world();
    if (!activeWorld)
        return std::unexpected(std::move(activeWorld.error()));
    World& worldRef = activeWorld->get();
    auto geometry = worldRef.geometry();
    SmallList<std::shared_ptr<PhysicsEntity>, 8> physicsEntities;
    auto scanned =
        worldRef.for_each_physics_candidate(region,
                                            [&](std::shared_ptr<Entity> const& candidate)
                                                -> std::expected<void, StarException> {
                                                if (auto physics = as<PhysicsEntity>(candidate))
                                                    physicsEntities.push_back(std::move(physics));
                                                return {};
                                            });
    if (!scanned)
        return std::unexpected(std::move(scanned.error()));
    static StringSet const emptyCategories;
    for (auto const& entity : physicsEntities) {
        if (ignorePhysicsEntities_.contains(entity->entity_id()))
            continue;
        for (std::size_t i = 0; i < entity->moving_collision_count(); ++i) {
            auto collision = entity->moving_collision(i);
            if (!collision)
                return std::unexpected(std::move(collision.error()));
            if (!*collision)
                continue;
            auto& candidate = **collision;
            auto const& categories = parameters().physicsEffectCategories;
            if (!candidate.categoryFilter.check(categories ? *categories : emptyCategories))
                continue;
            auto& poly = candidate.collision;
            poly.translate(geometry.nearest_to(region.min(), candidate.position));
            auto bounds = poly.bounding_box();
            if (!region.intersects(bounds))
                continue;
            auto keepGoing = callback({entity->entity_id(), i}, candidate.collisionKind,
                                      std::move(poly), bounds);
            if (!keepGoing)
                return std::unexpected(std::move(keepGoing.error()));
            if (!*keepGoing)
                return {};
        }
    }
    return {};
}

namespace {
// Keep normalization and projection as two rounded operations. Inlining across
// the zero-length guard lets fast-math cancel both lengths into a squared length.
[[clang::noinline]] float gradient_falloff(Line2F const& gradient, Vec2F const& offset) {
    auto normal = gradient.direction();
    float projected = offset[0] * normal[0] + offset[1] * normal[1];
    return 1.0 - std::clamp(projected / gradient.length(), -1.0f, 1.0f);
}
}  // namespace

std::expected<void, StarException> MovementController::update_force_regions() {
    auto activeWorld = world();
    if (!activeWorld)
        return std::unexpected(std::move(activeWorld.error()));
    World& worldRef = activeWorld->get();
    auto const pos = position();
    // An empty collision polygon still has a position for point-based radial forces.
    auto const bounds = collision_poly().empty() ? RectF(pos, pos) : collision_bound_box();
    return apply_force_regions_(worldRef, pos, bounds);
}

std::expected<void, StarException>
MovementController::apply_force_regions_(World& worldRef, Vec2F const& pos, RectF const& bounds) {
    static StringSet const emptyCategories;
    std::optional<PolyF> body;
    float bodyArea = 0;
    appliedForceRegion_ = false;

    auto applyForce = [&]<physics_force_region Region>(
                          Region const& region) -> std::expected<bool, StarException> {
        auto const& configured = parameters().physicsEffectCategories;
        if (!region.categoryFilter.check(configured ? *configured : emptyCategories))
            return false;
        auto const& geometry = worldRef.geometry();
        auto hit = geometry.rect_intersects_rect(bounds, region.bounding_box());
        if (!hit || !*hit)
            return hit;

        if constexpr (std::same_as<Region, RadialForceRegion>) {
            auto direction = geometry.diff(pos, region.center);
            float distance = vmag(direction);
            if (!(distance > 0 && distance < region.outerRadius) || region.innerRadius < 0 ||
                region.innerRadius > region.outerRadius)
                return false;
            // At equal radii only the inner ramp exists; at zero inner radius only the outer ramp exists.
            float incidence = distance < region.innerRadius
                                  ? distance / region.innerRadius
                                  : 1.0f - (distance - region.innerRadius) /
                                               (region.outerRadius - region.innerRadius);
            float control = region.controlForce * incidence;
            if (!(control > 0))
                return false;
            if (region.targetRadialVelocity < 0)
                direction = -direction;
            approach_velocity_along_angle(direction.angle(), std::abs(region.targetRadialVelocity),
                                          control, true);
        } else {
            if constexpr (std::same_as<Region, DirectionalForceRegion>) {
                if ((!region.xTargetVelocity && !region.yTargetVelocity) ||
                    region.controlForce == 0)
                    return false;
            }
            if (!body) {
                body.emplace(collision_body());
                bodyArea = body->signed_area();
            }
            if (bodyArea == 0)
                return false;
            auto overlap = geometry.poly_overlap_area(region.region, *body);
            if (!overlap)
                return std::unexpected(std::move(overlap.error()));
            if (*overlap == 0)
                return false;
            if constexpr (std::same_as<Region, DirectionalForceRegion>) {
                float overlapFactor = *overlap / bodyArea;
                float control = region.controlForce * overlapFactor;
                if (!(control > 0))
                    return false;
                if (region.xTargetVelocity)
                    approach_x_velocity(*region.xTargetVelocity, control);
                if (region.yTargetVelocity)
                    approach_y_velocity(*region.yTargetVelocity, control);
            } else {
                if (!(region.gradient.length() > 0))
                    return false;
                float falloff =
                    gradient_falloff(region.gradient, geometry.diff(pos, region.gradient.min()));
                float effect = (*overlap * falloff) / bodyArea;
                float control = region.baseControlForce * effect;
                if (!(control > 0))
                    return false;
                approach_velocity_along_angle(region.gradient.angle(),
                                              region.baseTargetVelocity * effect, control, true);
            }
        }
        return true;
    };

    auto applyForces =
        [&](std::span<PhysicsForceRegion const> forces) -> std::expected<void, StarException> {
        for (auto const& force : forces) {
            auto applied = std::visit(applyForce, force);
            if (!applied)
                return std::unexpected(std::move(applied.error()));
            appliedForceRegion_ |= *applied;
        }
        return {};
    };
    // Keep the snapshot alive across force callbacks, but don't allocate a
    // result vector for the common self-only or sparse query.
    SmallList<std::shared_ptr<PhysicsEntity>, 8> entities;
    auto scanned =
        worldRef.for_each_physics_candidate(bounds,
                                            [&](std::shared_ptr<Entity> const& entity)
                                                -> std::expected<void, StarException> {
                                                if (!ignorePhysicsEntities_.contains(
                                                        entity->entity_id()))
                                                    if (auto physics = as<PhysicsEntity>(entity))
                                                        entities.push_back(std::move(physics));
                                                return {};
                                            });
    if (!scanned)
        return std::unexpected(std::move(scanned.error()));
    for (auto const& entity : entities) {
        auto forces = entity->force_regions();
        if (!forces)
            return std::unexpected(std::move(forces.error()));
        if (auto result = applyForces(*forces); !result)
            return std::unexpected(std::move(result.error()));
    }
    return applyForces(worldRef.force_regions());
}

std::expected<void, StarException> MovementController::update_liquid_percentage() {
    auto activeWorld = world();
    if (!activeWorld)
        return std::unexpected(std::move(activeWorld.error()));
    return environment_.sample_liquid(activeWorld->get(), position(), collision_bound_box());
}

std::expected<void, StarException>
MovementController::Environment::sample_liquid(World& world, Vec2F const& pos,
                                               RectF const& bounds) {
    if (bounds.is_empty()) {
        liquid = world.liquid_level(Vec2I::floor(pos));
    } else {
        auto sample = world.liquid_level(bounds);
        if (!sample)
            return std::unexpected(std::move(sample.error()));
        liquid = *sample;
    }
    liquid.level = std::clamp(liquid.level, 0.f, 1.f);
    return {};
}

Vec2F MovementController::Environment::gravity_delta(float gravity, float dt, bool grounded,
                                                     float sliding) const {
    Vec2F delta;
    delta[1] -= gravity * dt;
    if (grounded && sliding != 0 && slope[1] != 0)
        delta += -slope * (slope[0] * slope[1]) * sliding;
    return delta;
}

Vec2F MovementController::Environment::apply_drag(Vec2F velocity, MovementParameters const& params,
                                                  float mass, float dt, bool grounded,
                                                  std::optional<float> staged) const {
    float factor =
        staged && !grounded
            ? *staged
            : MotionStorage::Sample::drag(liquid.level, *params.liquidFriction, *params.airFriction,
                                          grounded ? params.groundFriction : std::nullopt, mass,
                                          dt);
    return lerp(factor, velocity, grounded ? surfaceVelocity : Vec2F{});
}

void MovementController::set_on_ground(bool onGround) {
    onGround_.set(onGround);
}

bool MovementController::applied_force_region() const {
    return appliedForceRegion_;
}

Vec2F MovementController::collision_correction() const {
    return environment_.correction;
}

Vec2F MovementController::surface_slope() const {
    return environment_.slope;
}

Vec2F MovementController::surface_velocity() const {
    return environment_.surfaceVelocity;
}

std::expected<std::reference_wrapper<World>, StarException> MovementController::world() {
    if (!world_)
        return std::unexpected(MovementControllerException("MovementController not initialized!"));
    return *world_;
}

void MovementController::gather_islands_(MotionStorage& storage) {
    auto& inputs = storage.islandInputs_;
    std::size_t contacts = 0;
    for (std::size_t w = 0; w < storage.islandCandidates_.size(); ++w) {
        auto bits = storage.islandCandidates_[w] & storage.activity_[w].collision;
        for (; bits; bits &= bits - 1) {
            auto i = w * 64 + std::countr_zero(bits);
            auto const& prediction = storage.predictions_[i];
            auto const& plan = prediction.integration;
            if (!plan.steps || !std::holds_alternative<RectF>(plan.path) ||
                prediction.version != storage.revisions_[i].version ||
                prediction.handle != storage.handles_[i])
                continue;
            auto const& controller = storage.flights_[storage.rows_[i].flight].controller.get();
            auto const& terrain = controller.workingCollisions_;
            if (controller.resting_ || terrain.empty() || terrain.size() > ISLAND_LIMIT)
                continue;
            auto position = controller.MovementController::position();
            auto rotation = controller.MovementController::rotation();
            auto target = controller.motion_.local_bounds_(rotation).translated(position)
                              .translated(plan.movement);
            // A failed or nested query can have replaced the previous snapshot.
            // A dynamic member cannot be solved as an independent static patch.
            bool touches = false;
            for (auto const& cp : terrain) {
                if (cp.movingCollisionId || cp.collisionKind != CollisionKind::Block) {
                    touches = false;
                    break;
                }
                touches |= target.intersects(cp.polyBounds, false);
            }
            if (!touches)
                continue;
            if (storage.islandIndex_.empty())
                storage.islandIndex_.resize(storage.activity_.size());
            storage.islandIndex_[w].append(i, inputs.size());
            inputs.push_back({std::cref(controller.motion_.shape_), terrain, position, rotation,
                              plan.movement, storage.predictionDt_ / plan.steps,
                              controller.motion_.scalar_(MotionScalar::MaxCorrection), contacts});
            contacts += terrain.size();
        }
    }
    if (inputs.size() < 2 * ISLAND_GRAIN) {
        // A tiny patch is cheaper to solve once against the live candidates.
        inputs.clear();
        storage.islandIndex_.clear();
        return;
    }
    storage.islands_.resize(inputs.size());
    storage.islandTerrain_.resize(contacts);
}

std::expected<void, StarException> MovementController::solve_islands_(MotionStorage& storage,
                                                                      SimulationBatches batches) {
    auto inputs = std::span(std::as_const(storage.islandInputs_));
    auto islands = std::span(storage.islands_);
    auto candidates = std::span(storage.islandTerrain_);
    std::array<CollisionWorkspace, SimulationBatches::MAX_PARTITIONS> workspaces;
    auto solve = [&](std::size_t first, std::size_t end,
                     std::size_t slot) -> std::expected<void, StarException> {
        auto& workspace = workspaces[slot];
        for (auto j = first; j < end; ++j) {
            auto const& input = inputs[j];
            auto& plan = islands[j];
            plan.body = input.shape.get();
            plan.body.rotate(input.rotation);
            plan.body.translate(input.position);
            plan.movement = input.movement;
            plan.dt = input.dt;
            plan.correction = input.correction;
            plan.offset = input.offset;
            plan.count = input.terrain.size();
            auto patch = candidates.subspan(plan.offset, plan.count);
            // The last solve may have permuted even equal-distance contacts.
            // Replay the original enumeration, not its final sorted order.
            for (auto const& cp : input.terrain)
                patch[cp.ordinal] = cp;
            auto center = plan.count > 1 ? plan.body.center() : Vec2F{};
            auto solved = collision_move_(patch, plan.body, plan.movement, false, false,
                                          plan.correction, 0, center, plan.dt, {}, workspace);
            plan.result = solved ? std::optional{*solved} : std::nullopt;
        }
        return {};
    };
    auto ran = batches.shared_world().run_balanced(inputs.size(), ISLAND_GRAIN, solve);
    storage.islandInputs_.clear();
    if (!ran)
        storage.islandIndex_.clear();
    return ran;
}

std::optional<MovementController::CollisionResult>
MovementController::take_island_(PolyF const& body, Vec2F movement, float dt, float correction) {
    // The live query can reenter and repack the pool. Resolve membership
    // again before touching any compact index, even for an unchanged pose.
    auto link = std::get_if<MotionRow::Bound>(&motion_.location_);
    if (!link)
        return {};
    auto& [storage, i] = *link;
    if (i / 64 >= storage.islandIndex_.size() || i >= storage.predictions_.size() ||
        storage.predictions_[i].handle != storage.handles_[i])
        return {};
    auto index = storage.islandIndex_[i / 64].lookup(i);
    if (!index)
        return {};
    auto& plan = storage.islands_[*index];
    auto solved = std::exchange(plan.result, std::nullopt);
    auto same = [](auto const& a, auto const& b) {
        using Bits = std::array<std::byte, sizeof(a)>;
        return std::bit_cast<Bits>(a) == std::bit_cast<Bits>(b);
    };
    if (!solved || workingCollisions_.size() != plan.count || !same(plan.movement, movement) ||
        !same(plan.dt, dt) || !same(plan.correction, correction) ||
        !std::ranges::equal(plan.body, body, same))
        return {};
    auto patch = std::span(storage.islandTerrain_).subspan(plan.offset, plan.count);
    for (auto const& cp : patch) {
        auto const& live = workingCollisions_[cp.ordinal];
        if (live.movingCollisionId || live.collisionKind != CollisionKind::Block ||
            !same(live.polyBounds, cp.polyBounds) || !same(live.sortPosition, cp.sortPosition) ||
            !std::ranges::equal(live.poly, cp.poly, same))
            return {};
    }
    return solved;
}

CollisionKind MovementController::max_or_null_collision_(CollisionKind a, CollisionKind b) {
    if (a == CollisionKind::Null || b == CollisionKind::Null)
        return CollisionKind::Null;
    else
        return std::max(a, b);
}

std::expected<MovementController::CollisionResult, StarException>
MovementController::collision_move_(std::span<CollisionPoly> collisionPolys, PolyF const& body,
                                    Vec2F const& movement, bool ignorePlatforms,
                                    bool enableSurfaceSlopeCorrection, float maximumCorrection,
                                    float maximumPlatformCorrection, Vec2F sortCenter, float dt,
                                    SimulationBatches const& batches,
                                    CollisionWorkspace& workspace) {
    performance::Span collisionTiming(performance::Metric::CollisionSolve);
    constexpr unsigned MAXIMUM_SEPARATION_LOOPS = 3;
    constexpr float SLIDE_ANGLE = std::numbers::pi / 3;
    constexpr float SLIDE_CORRECTION_LIMIT = 0.2f;
    float separationTolerance = 0.001f * (dt * 60.f);
    maximumPlatformCorrection *= (dt * 60.f);

    if (body.empty() || collisionPolys.empty())
        return CollisionResult{movement,           Vec2F(), {}, false, false, Vec2F(1, 0),
                               CollisionKind::None};

    // The center and candidate positions stay fixed through all separation passes.
    // Cache their distances, but not an unstable sort's permutation of equal keys.
    if (collisionPolys.size() > 1)
        for (auto& cp : collisionPolys)
            cp.sortDistance = vmag_squared(cp.sortPosition - sortCenter);

    auto& [checkBody, scratch] = workspace;
    checkBody = body;
    checkBody.translate(movement);
    Vec2F totalCorrection{};
    CollisionKind maxCollided = CollisionKind::None;
    std::optional<MovingCollisionId> surfaceMovingCollisionId;

    CollisionSeparation separation = {};
    bool firstSeparation = collisionPolys.size() > 1;
    std::optional<bool> repeatSort;
    if (!firstSeparation)
        repeatSort = false;
    auto separate = [&](bool platformsIgnored, bool upward) -> std::expected<void, StarException> {
        bool sortRequired = std::exchange(firstSeparation, false);
        if (!sortRequired) {
            // Strictly increasing keys have exactly one order. Ties and unordered
            // comparisons must retain every legacy sort, including its tie reshuffle.
            if (!repeatSort.has_value()) {
                repeatSort = std::adjacent_find(collisionPolys.begin(), collisionPolys.end(),
                                                [](CollisionPoly const& a, CollisionPoly const& b) {
                                                    return !(a.sortDistance < b.sortDistance);
                                                }) != collisionPolys.end();
            }
            sortRequired = *repeatSort;
        }
        if (sortRequired) {
            std::sort(collisionPolys.begin(), collisionPolys.end(),
                      [](CollisionPoly const& a, CollisionPoly const& b) {
                          return a.sortDistance < b.sortDistance;
                      });
        }
        auto pass = collision_separate_(collisionPolys, checkBody, platformsIgnored,
                                        maximumPlatformCorrection, upward, separationTolerance,
                                        scratch, batches);
        if (!pass)
            return std::unexpected(std::move(pass.error()));
        separation = *pass;
        return {};
    };

    if (enableSurfaceSlopeCorrection) {
        // Try separating upward first. Leave the translated body intact for the
        // normal pass unless the slope correction is accepted.
        if (auto pass = separate(ignorePlatforms, true); !pass)
            return std::unexpected(std::move(pass.error()));
        totalCorrection += separation.correction;
        maxCollided = max_or_null_collision_(maxCollided, separation.collisionKind);
        surfaceMovingCollisionId = separation.movingCollisionId;
        if (separation.solutionFound) {
            Vec2F upwardResult = movement + separation.correction;
            float upMag = upwardResult.magnitude();
            if (!(upMag < SLIDE_CORRECTION_LIMIT)) {
                float angleHoriz =
                    std::min(Vec2F(1, 0).angle_between_normalized(upwardResult / upMag),
                             Vec2F(-1, 0).angle_between_normalized(upwardResult / upMag));
                separation.solutionFound = angleHoriz < SLIDE_ANGLE;
            }
            if (separation.solutionFound && totalCorrection.magnitude() > maximumCorrection)
                separation.solutionFound = false;
            if (separation.solutionFound)
                checkBody.translate(separation.correction);
        }
    }

    if (!separation.solutionFound) {
        totalCorrection = Vec2F();
        for (std::size_t i = 0; i < MAXIMUM_SEPARATION_LOOPS; ++i) {
            if (auto pass = separate(ignorePlatforms, false); !pass)
                return std::unexpected(std::move(pass.error()));
            totalCorrection += separation.correction;
            checkBody.translate(separation.correction);
            maxCollided = max_or_null_collision_(maxCollided, separation.collisionKind);
            surfaceMovingCollisionId = {};

            if (totalCorrection.magnitude() > maximumCorrection) {
                separation.solutionFound = false;
                break;
            }
            if (separation.solutionFound)
                break;
        }
    }

    if (!separation.solutionFound && movement != Vec2F()) {
        // Retry from the original body, ignoring platforms.
        checkBody = body;
        totalCorrection = -movement;
        for (std::size_t i = 0; i < MAXIMUM_SEPARATION_LOOPS; ++i) {
            if (auto pass = separate(true, false); !pass)
                return std::unexpected(std::move(pass.error()));
            totalCorrection += separation.correction;
            checkBody.translate(separation.correction);
            maxCollided = max_or_null_collision_(maxCollided, separation.collisionKind);

            if (totalCorrection.magnitude() > maximumCorrection) {
                separation.solutionFound = false;
                break;
            }
            if (separation.solutionFound)
                break;
        }
    }

    if (!separation.solutionFound)
        return CollisionResult{Vec2F(), -movement, {}, true, true, Vec2F(1, 0), maxCollided};

    CollisionResult result;
    result.movement = movement + totalCorrection;
    result.correction = totalCorrection;
    result.onGround = result.correction[1] > separationTolerance;
    result.surfaceMovingCollisionId = surfaceMovingCollisionId;
    result.collisionKind = maxCollided;
    result.groundSlope = Vec2F(1, 0);
    if (result.onGround) {
        // Ground slope comes from the touching terrain edge with the greatest
        // horizontal overlap, not from an edge of the moving body.
        float maxSideHorizontalOverlap = 0.0f;
        RectF touchingBounds = checkBody.bounding_box();
        touchingBounds.pad(separationTolerance);
        for (auto const& cp : collisionPolys) {
            if (!cp.polyBounds.intersects(touchingBounds))
                continue;

            for (std::size_t i = 0; i < cp.poly.sides(); ++i) {
                auto side = cp.poly.side(i);
                RectF sideBounds = RectF::bound_box_of(side.min(), side.max());
                float sideHorizontalOverlap = sideBounds.overlap(touchingBounds).width();
                if (sideHorizontalOverlap > maxSideHorizontalOverlap) {
                    for (auto const& bodyVertex : checkBody) {
                        float t = std::clamp(side.line_projection(bodyVertex), 0.0f, 1.0f);
                        Vec2F nearPoint = side.eval(t);
                        if (nearPoint[1] > cp.sortPosition[1]) {
                            // Keep the original vertex walk: an early break changes Release
                            // vectorization and the published slope by one ULP on flat edges.
                            if (vmag_squared(bodyVertex - nearPoint) <=
                                square(separationTolerance)) {
                                maxSideHorizontalOverlap = sideHorizontalOverlap;
                                result.groundSlope = side.diff().normalized();
                                if (result.groundSlope[0] < 0)
                                    result.groundSlope *= -1;
                            }
                        }
                    }
                }
            }
        }
    }
    return result;
}

namespace {
struct Contact {
    std::size_t index;
    Vec2F overlap;
};
constexpr std::size_t CONTACT_GRAIN = 512;

// A correction invalidates *all* later tests, including broad-phase misses.
// At a fixed pose each partition need only report its first accepted SAT hit.
template <typename Broad, typename Narrow>
std::expected<Contact, StarException> first_contact(std::size_t first, std::size_t end,
                                                    SimulationBatches const& batches,
                                                    Broad const& broad, Narrow const& narrow) {
    // Compact and dispatch only when the SAT work amortizes a joined wave.
    constexpr std::size_t WINDOW = 4 * CONTACT_GRAIN;
    // Actor queries usually fit in a handful of lanes. Stage only the pure
    // bounds tests, then consume SAT in sorted order. A hit discards all later
    // lanes; the next batch starts at the corrected pose, not at a group edge.
    auto prefix = batches.parallel(end - first, CONTACT_GRAIN) ? first + 4 : end;
    for (; prefix - first >= 4; first += 4) {
        unsigned mask = unsigned(broad(first)) | (unsigned(broad(first + 1)) << 1) |
                        (unsigned(broad(first + 2)) << 2) | (unsigned(broad(first + 3)) << 3);
        while (mask) {
            auto index = first + std::countr_zero(mask);
            if (auto hit = narrow(index))
                return Contact{index, *hit};
            mask &= mask - 1;
        }
    }
    for (; first < prefix; ++first)
        if (broad(first))
            if (auto hit = narrow(first))
                return Contact{first, *hit};

    while (first < end) {
        std::array<std::uint16_t, WINDOW> offsets;
        auto width = std::min(WINDOW, end - first);
        std::size_t count = 0;
        for (std::size_t i = 0; i < width; ++i)
            if (broad(first + i))
                offsets[count++] = static_cast<std::uint16_t>(i);

        auto search = [&](std::size_t begin, std::size_t limit) {
            for (auto i = begin; i < limit; ++i) {
                auto index = first + offsets[i];
                if (auto hit = narrow(index))
                    return Contact{index, *hit};
            }
            return Contact{end, {}};
        };
        if (!batches.parallel(count, CONTACT_GRAIN)) {
            auto hit = search(0, count);
            if (hit.index != end)
                return hit;
        } else {
            std::array<Contact, SimulationBatches::MAX_PARTITIONS> contacts;
            auto ran = batches.run(count, CONTACT_GRAIN,
                                   [&](std::size_t begin, std::size_t limit,
                                       std::size_t slot) -> std::expected<void, StarException> {
                                       contacts[slot] = search(begin, limit);
                                       return {};
                                   });
            if (!ran)
                return std::unexpected(std::move(ran.error()));
            for (auto const& hit : std::span(contacts).first(
                     SimulationBatches::partition_count(count, CONTACT_GRAIN)))
                if (hit.index != end)
                    return hit;
        }
        first += width;
    }
    return Contact{end, {}};
}
}  // namespace

std::expected<MovementController::CollisionSeparation, StarException>
MovementController::collision_separate_(std::span<CollisionPoly const> collisionPolys,
                                        PolyF const& poly, bool ignorePlatforms,
                                        float maximumPlatformCorrection, bool upward,
                                        float separationTolerance, PolyF& scratch,
                                        SimulationBatches const& batches) {
    CollisionSeparation separation = {};
    separation.collisionKind = CollisionKind::None;
    separation.solutionFound = true;
    if (collisionPolys.empty())
        return separation;

    bool corrected = false;
    RectF correctedBounds = poly.bounding_box();

    // A marching-squares boundary between two rectangles is not a surface.
    // If SAT would push across that boundary, solve against their exact union
    // at the same point in contact order. Keep genuine ends and slopes intact.
    auto isRectangle = [](CollisionPoly const& cp) {
        if (cp.poly.sides() != 4)
            return false;
        auto const& bounds = cp.polyBounds;
        for (auto const& point : cp.poly)
            for (unsigned i = 0; i < 2; ++i)
                if (point[i] != bounds.min()[i] && point[i] != bounds.max()[i])
                    return false;
        return true;
    };
    auto resolveSeam = [&](CollisionPoly const& cp, PolyF const& current, Vec2F& overlap) {
        unsigned axis = overlap[0] != 0 ? 0 : 1;
        unsigned across = 1 - axis;
        if (overlap[across] != 0 || cp.movingCollisionId ||
            cp.collisionKind < CollisionKind::Dynamic)
            return;

        auto const& bounds = cp.polyBounds;
        bool positive = overlap[axis] > 0;
        float edge = positive ? bounds.max()[axis] : bounds.min()[axis];
        if (correctedBounds.min()[axis] >= edge || correctedBounds.max()[axis] <= edge ||
            !isRectangle(cp))
            return;

        for (auto const& other : collisionPolys) {
            auto const& adjacent = other.polyBounds;
            if ((positive ? adjacent.min()[axis] : adjacent.max()[axis]) != edge ||
                adjacent.min()[across] != bounds.min()[across] ||
                adjacent.max()[across] != bounds.max()[across] ||
                other.collisionKind != cp.collisionKind || other.movingCollisionId ||
                !isRectangle(other))
                continue;

            // Before the first correction scratch does not yet hold the body.
            PolyF temporary;
            auto& joined = corrected ? temporary : scratch;
            joined = cp.poly;
            for (auto& point : joined)
                if (point[axis] == edge)
                    point[axis] = positive ? adjacent.max()[axis] : adjacent.min()[axis];
            overlap = current.sat_intersection(joined).overlap;
            return;
        }
    };
    // On a normal pass the suffix after the last hit has already failed
    // exactly the verification SAT at the final pose (or was a platform).
    // Directional SAT is different, so an upward pass must recheck everything.
    // Leave potentially fallible worker dispatch boundaries intact.
    bool const reuseSuffix = !upward && !batches.parallel(collisionPolys.size(), CONTACT_GRAIN);
    std::size_t verifyEnd = collisionPolys.size();
    auto findContact = [&](std::size_t first, bool verify) {
        auto const& current = corrected ? scratch : poly;
        auto broad = [&](std::size_t i) {
            auto const& cp = collisionPolys[i];
            return !((verify || ignorePlatforms) && cp.collisionKind == CollisionKind::Platform) &&
                   correctedBounds.intersects(cp.polyBounds, false);
        };
        auto narrow = [&](std::size_t i) -> std::optional<Vec2F> {
            auto const& cp = collisionPolys[i];
            PolyF::IntersectResult hit;
            if (!verify && upward)
                hit = current.directional_sat_intersection(cp.poly, Vec2F(0, 1), false);
            else if (cp.collisionKind == CollisionKind::Platform)
                hit = current.directional_sat_intersection(cp.poly, Vec2F(0, 1), true);
            else
                hit = current.sat_intersection(cp.poly);

            if (!hit.intersects)
                return {};
            if (verify) {
                if (!(hit.overlap.magnitude_squared() > square(separationTolerance)))
                    return {};
            } else if (cp.collisionKind == CollisionKind::Platform &&
                       (hit.overlap[1] <= 0 || hit.overlap[1] > maximumPlatformCorrection)) {
                return {};
            }
            return hit.overlap;
        };
        return first_contact(first, verify ? verifyEnd : collisionPolys.size(), batches, broad,
                             narrow);
    };
    for (std::size_t first = 0; first < collisionPolys.size();) {
        auto hit = findContact(first, false);
        if (!hit)
            return std::unexpected(std::move(hit.error()));
        if (hit->index == collisionPolys.size())
            break;
        auto const& cp = collisionPolys[hit->index];
        first = hit->index + 1;
        if (reuseSuffix)
            verifyEnd = first;
        if (!upward && collisionPolys.size() > 1)
            resolveSeam(cp, corrected ? scratch : poly, hit->overlap);

        // Copy only at the first accepted correction, reusing capacity from any
        // previous pass. The caller moves its body once by the accumulated vector;
        // this scratch must instead receive each individual overlap in order.
        if (!corrected) {
            scratch = poly;
            corrected = true;
        }
        scratch.translate(hit->overlap);
        correctedBounds = scratch.bounding_box();
        separation.correction += hit->overlap;
        if (cp.movingCollisionId)
            separation.movingCollisionId = cp.movingCollisionId;
        separation.collisionKind =
            max_or_null_collision_(separation.collisionKind, cp.collisionKind);
    }

    if (corrected) {
        auto residual = findContact(0, true);
        if (!residual)
            return std::unexpected(std::move(residual.error()));
        if (residual->index != verifyEnd) {
            separation.collisionKind =
                max_or_null_collision_(separation.collisionKind,
                                       collisionPolys[residual->index].collisionKind);
            separation.solutionFound = false;
        }
    }
    return separation;
}

std::expected<void, StarException>
MovementController::validate_parameters_(MovementParameters const& parameters) {
    if (!parameters.speedLimit)
        return std::unexpected(
            MovementControllerException("Missing movement parameter 'speedLimit'"));
    if (!parameters.gravityEnabled)
        return std::unexpected(
            MovementControllerException("Missing movement parameter 'gravityEnabled'"));
    if (!parameters.gravityMultiplier)
        return std::unexpected(
            MovementControllerException("Missing movement parameter 'gravityMultiplier'"));
    if (!parameters.maxMovementPerStep)
        return std::unexpected(
            MovementControllerException("Missing movement parameter 'maxMovementPerStep'"));
    if (!parameters.collisionEnabled)
        return std::unexpected(
            MovementControllerException("Missing movement parameter 'collisionEnabled'"));
    if (!parameters.ignorePlatformCollision)
        return std::unexpected(
            MovementControllerException("Missing movement parameter 'ignorePlatformCollision'"));
    if (!parameters.maximumCorrection)
        return std::unexpected(
            MovementControllerException("Missing movement parameter 'maximumCorrection'"));
    if (!parameters.maximumPlatformCorrection)
        return std::unexpected(
            MovementControllerException("Missing movement parameter 'maximumPlatformCorrection'"));
    if (!parameters.maximumPlatformCorrectionVelocityFactor)
        return std::unexpected(MovementControllerException(
            "Missing movement parameter 'maximumPlatformCorrectionVelocityFactor'"));
    if (!parameters.enableSurfaceSlopeCorrection)
        return std::unexpected(MovementControllerException(
            "Missing movement parameter 'enableSurfaceSlopeCorrection'"));
    if (!parameters.stickyCollision)
        return std::unexpected(
            MovementControllerException("Missing movement parameter 'stickyCollision'"));
    if (!parameters.stickyForce)
        return std::unexpected(
            MovementControllerException("Missing movement parameter 'stickyForce'"));
    if (!parameters.bounceFactor)
        return std::unexpected(
            MovementControllerException("Missing movement parameter 'bounceFactor'"));
    if (!parameters.stopOnFirstBounce)
        return std::unexpected(
            MovementControllerException("Missing movement parameter 'stopOnFirstBounce'"));
    if (!parameters.liquidBuoyancy)
        return std::unexpected(
            MovementControllerException("Missing movement parameter 'liquidBuoyancy'"));
    if (!parameters.airBuoyancy)
        return std::unexpected(
            MovementControllerException("Missing movement parameter 'airBuoyancy'"));
    if (!parameters.slopeSlidingFactor)
        return std::unexpected(
            MovementControllerException("Missing movement parameter 'slopeSlidingFactor'"));
    if (!parameters.frictionEnabled)
        return std::unexpected(
            MovementControllerException("Missing movement parameter 'frictionEnabled'"));
    if (!parameters.liquidFriction)
        return std::unexpected(
            MovementControllerException("Missing movement parameter 'liquidFriction'"));
    if (!parameters.airFriction)
        return std::unexpected(
            MovementControllerException("Missing movement parameter 'airFriction'"));
    if (!parameters.groundFriction)
        return std::unexpected(
            MovementControllerException("Missing movement parameter 'groundFriction'"));
    if (!parameters.collisionPoly)
        return std::unexpected(
            MovementControllerException("Missing movement parameter 'collisionPoly'"));
    if (!parameters.mass)
        return std::unexpected(MovementControllerException("Missing movement parameter 'mass'"));
    return {};
}

void MovementController::update_parameters_(bool refreshInterpolators) {
    // Live network fields can diverge from their configured values. Restore
    // them even for a patch that omits collision_poly and mass.
    auto const& params = parameters();
    if (motion_.flag_(MotionFlag::CollisionEnabled) != *params.collisionEnabled ||
        motion_.flag_(MotionFlag::GravityEnabled) != *params.gravityEnabled ||
        motion_.scalar_(MotionScalar::GravityMultiplier) != *params.gravityMultiplier)
        resting_ = false;
    set_collision_poly(*params.collisionPoly);
    mass_.set(*params.mass);
    MotionRow::Scalar<MotionScalar::GravityMultiplier>{motion_}.set(*params.gravityMultiplier);
    MotionRow::Scalar<MotionScalar::MaxStep>{motion_}.set(*params.maxMovementPerStep);
    MotionRow::Scalar<MotionScalar::MaxCorrection>{motion_}.set(*params.maximumCorrection);
    MotionRow::Scalar<MotionScalar::SpeedLimit>{motion_}.set(*params.speedLimit);
    MotionRow::Scalar<MotionScalar::AirBuoyancy>{motion_}.set(*params.airBuoyancy);
    MotionRow::Scalar<MotionScalar::LiquidBuoyancy>{motion_}.set(*params.liquidBuoyancy);
    MotionRow::Scalar<MotionScalar::AirFriction>{motion_}.set(*params.airFriction);
    MotionRow::Scalar<MotionScalar::LiquidFriction>{motion_}.set(*params.liquidFriction);
    MotionRow::Flag<MotionFlag::FrictionEnabled>{motion_}.set(*params.frictionEnabled);
    MotionRow::Flag<MotionFlag::CollisionEnabled>{motion_}.set(*params.collisionEnabled);
    MotionRow::Flag<MotionFlag::GravityEnabled>{motion_}.set(*params.gravityEnabled);
    if (refreshInterpolators)
        update_position_interpolators_();
}

void MovementController::update_position_interpolators_() {
    if (world_)
        xPosition_.set_interpolator(
            world_->get().geometry().x_lerp_function(parameters().discontinuityThreshold));
    else
        xPosition_.set_interpolator(
            [limit = parameters().discontinuityThreshold](float const& offset, float const& from,
                                                          float const& to) {
                return lerp_with_limit<float, float>(limit, offset, from, to);
            });
    yPosition_.set_interpolator([limit = parameters().discontinuityThreshold](float const& offset,
                                                                              float const& from,
                                                                              float const& to) {
        return lerp_with_limit<float, float>(limit, offset, from, to);
    });
}

std::expected<void, StarException> MovementController::query_collisions_(RectF const& region) {
    performance::Span collisionTiming(performance::Metric::CollisionQuery);
    auto activeWorld = world();
    if (!activeWorld)
        return std::unexpected(std::move(activeWorld.error()));
    World& worldRef = activeWorld->get();
    // Keep the in-progress snapshot local: a moving shape can reenter the
    // controller. Neither a nested query nor a failed one may publish a prefix.
    auto candidates = std::exchange(workingCollisions_, {});
    std::size_t terrainCount = 0;
    auto geometry = worldRef.geometry();
    auto appendBlock = [&](CollisionBlock const& block) -> std::expected<void, StarException> {
        if (block.kind == CollisionKind::None || block.poly.empty())
            return {};
        auto base = block.poly.vertex(0);
        auto translation = geometry.nearest_to(region.min(), base) - base;
        auto bounds = block.polyBounds.translated(translation);
        if (!region.intersects(bounds))
            return {};

        // Overwrite the previous sorted slots in live enumeration order. Only
        // recycle surplus buffers when the number of terrain contacts changes.
        if (terrainCount == candidates.size())
            candidates.emplace_back();
        auto& candidate = candidates[terrainCount++];
        candidate.ordinal = static_cast<std::uint32_t>(terrainCount - 1);
        // A moving shape may have sorted ahead of terrain. It brings fresh
        // storage on every query; don't accumulate displaced terrain buffers.
        if (candidate.movingCollisionId)
            candidate.poly = {};
        if (candidate.poly.empty() && !collisionBuffers_.empty()) {
            candidate.poly = std::move(collisionBuffers_.back());
            collisionBuffers_.pop_back();
        }
        candidate.poly = block.poly;
        if (translation != Vec2F{})
            candidate.poly.translate(translation);
        candidate.polyBounds = bounds;
        candidate.sortPosition = center_of_tile(block.space);
        candidate.movingCollisionId.reset();
        candidate.collisionKind = block.kind;
        return {};
    };
    auto blocks = worldRef.for_each_collision_block(RectI::integral(region.padded(1)), appendBlock);
    if (!blocks)
        return std::unexpected(std::move(blocks.error()));
    while (candidates.size() > terrainCount) {
        auto& candidate = candidates.back();
        if (!candidate.movingCollisionId)
            collisionBuffers_.push_back(std::move(candidate.poly));
        candidates.pop_back();
    }

    auto moving =
        for_each_moving_collision(region,
                                  [&](MovingCollisionId id, CollisionKind kind, PolyF&& poly,
                                      RectF const& bounds) -> std::expected<bool, StarException> {
                                      auto center = poly.center();
                                      candidates.emplace_back(CollisionPoly{std::move(poly),
                                                                            bounds,
                                                                            center,
                                                                            id,
                                                                            kind,
                                                                            {}});
                                      return true;
                                  });
    if (!moving)
        return std::unexpected(std::move(moving.error()));
    workingCollisions_ = std::move(candidates);
    return {};
}

}  // namespace Star
