module;
import std;
import star.string;
import star.set;
import star.format;
import star.json;
import star.id_map;
import star.poly;
import star.game_types;
import star.liquid_types;
import star.casting;
import star.vector;
import star.data_stream;
import star.strong_typedef;
import star.bi_map;
import star.list;

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.collision_block;
import star.force_regions;
import star.physics_entity;

import star.net_element_basic_fields;
import star.net_element_float_fields;
import star.net_element_group;
import star.motion_storage;
import star.simulation_batches;

import star.rect;
namespace Star {

class World;
class Root;
class Assets;

struct MovementControllerExceptionTag {
    static constexpr std::string_view name() {
        return "MovementControllerException";
    }
};
using MovementControllerException = StarError<MovementControllerExceptionTag, StarException>;

// List of all movement parameters that define a specific sort of movable
// object.  Each parameter is optional so that this structure can be used to
// selectively merge a specific set of parameters on top of another.
struct MovementParameters {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, MovementParameters& value);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, MovementParameters const& value);
    // Load sensible defaults from a config file.
    [[nodiscard]] static std::expected<MovementParameters, StarException>
    sensible_defaults(Root& root);
    [[nodiscard]] static std::expected<MovementParameters, StarException>
    sensible_defaults(Assets const& assets);

    // Construct parameters from config with only those specified in the config
    // set, if any.
    MovementParameters();
    [[nodiscard]] static std::expected<MovementParameters, StarException>
    create(Json const& config);

    // Merge the given set of movement parameters on top of this one, with any
    // set parameters in rhs overwriting the ones in this set.
    MovementParameters merge(MovementParameters const& rhs) const;

    [[nodiscard]] std::expected<Json, StarException> to_json() const;

    std::optional<float> mass;
    std::optional<float> gravityMultiplier;
    std::optional<float> liquidBuoyancy;
    std::optional<float> airBuoyancy;
    std::optional<float> bounceFactor;
    // If set to true, during an update that has more than one internal movement
    // step, the movement will stop on the first bounce.
    std::optional<bool> stopOnFirstBounce;
    // Cheat when sliding on the ground, by trying to correct upwards before
    // other directions (within a set limit).  Allows smooth sliding along
    // horizontal ground without losing horizontal speed.
    std::optional<bool> enableSurfaceSlopeCorrection;
    std::optional<float> slopeSlidingFactor;
    std::optional<float> maxMovementPerStep;
    std::optional<float> maximumCorrection;
    std::optional<float> speedLimit;
    std::optional<float> discontinuityThreshold;

    std::optional<PolyF> collisionPoly;

    std::optional<bool> stickyCollision;
    std::optional<float> stickyForce;

    std::optional<float> airFriction;
    std::optional<float> liquidFriction;
    std::optional<float> groundFriction;

    std::optional<bool> collisionEnabled;
    std::optional<bool> frictionEnabled;
    std::optional<bool> gravityEnabled;

    std::optional<bool> ignorePlatformCollision;
    std::optional<float> maximumPlatformCorrection;
    std::optional<float> maximumPlatformCorrectionVelocityFactor;

    std::optional<StringSet> physicsEffectCategories;

    std::optional<int> restDuration;
};

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, MovementParameters& movementParameters);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, MovementParameters const& movementParameters);

class MovementController : public NetElementGroup {
public:
    // Constructs a MovementController with parameters loaded from sensible
    // defaults, and the given parameters (if any) applied on top of them.
    [[nodiscard]] static std::expected<std::shared_ptr<MovementController>, StarException>
    create(Root& root, MovementParameters const& parameters = {});
    [[nodiscard]] static std::expected<std::shared_ptr<MovementController>, StarException>
    from_template(Root& root, std::shared_ptr<MovementParameters const> parameters);

    MovementParameters const& parameters() const;

    // Apply any set parameters from the given set on top of the current set.
    [[nodiscard]] std::expected<void, StarException>
    apply_parameters(MovementParameters const& parameters);

    // Reset the parameters from the sensible defaults, and apply the given
    // parameters (if any) on top of them.
    [[nodiscard]] std::expected<void, StarException>
    reset_parameters(MovementParameters const& parameters = MovementParameters());

    // Stores and loads position, velocity, and rotation.
    Json store_state() const;
    [[nodiscard]] std::expected<void, StarException> load_state(Json const& state);

    // Currently active mass parameter
    float mass() const;

    // Currently active collisionPoly parameter
    PolyF const& collision_poly() const;
    void set_collision_poly(PolyF const& poly);

    virtual Vec2F position() const;
    std::uint64_t position_version() const noexcept {
        return motion_.positionVersion_;
    }
    float x_position() const;
    float y_position() const;

    Vec2F velocity() const;
    float x_velocity() const;
    float y_velocity() const;

    virtual float rotation() const;

    // CollisionPoly rotated and translated by position
    PolyF collision_body() const;

    // Gets the bounding box of the collisionPoly() rotated by current rotation,
    // but not translated into world space
    RectF local_bound_box() const;

    // Shorthand for getting the bound box of the current collisionBody()
    RectF collision_bound_box() const;

    // Is the collision body colliding with any collision geometry.
    bool is_colliding() const;
    // Is the collision body colliding with special "Null" collision blocks.
    bool is_null_colliding() const;

    // Is the body currently stuck in an un-solvable collision.
    bool is_collision_stuck() const;

    // If this body is sticking, this is the angle toward the surface it's stuck to
    std::optional<float> sticking_direction() const;

    // From 0.0 to 1.0, the amount of the collision body (or if the collision
    // body is null, just the center position) that is in liquid.
    float liquid_percentage() const;

    // Returns the liquid that the body is most in, if any
    LiquidId liquid_id() const;

    bool on_ground() const;
    bool zero_g() const;

    bool at_world_limit(bool bottomOnly = false) const;

    void set_position(Vec2F position);
    // Explicit presentation discontinuities are separate from physics integration,
    // which also uses setPosition internally.
    void reset_presentation() {
        ++presentationEpoch_;
    }
    std::uint64_t presentation_epoch() const {
        return presentationEpoch_;
    }
    void set_x_position(float xPosition);
    void set_y_position(float yPosition);

    void translate(Vec2F const& direction);

    void set_velocity(Vec2F velocity);
    void set_x_velocity(float xVelocity);
    void set_y_velocity(float yVelocity);

    void add_momentum(Vec2F const& momentum);

    void set_rotation(float angle);

    // Apply one timestep of rotation.
    void rotate(float rotationRate);

    // Apply one timestep of acceleration.
    void accelerate(Vec2F const& acceleration);

    // Apply one timestep of force.
    void force(Vec2F const& force);

    // Apply up to the maxControlForce of force to approach the given velocity.
    void approach_velocity(Vec2F const& targetVelocity, float maxControlForce);

    // Approach a velocity in the given angle, ignoring the component of velocity
    // normal to that angle.  If positiveOnly is true, then only approaches the
    // velocity by applying force in the direction of the given angle, never
    // opposite it, so avoids slowing down.
    void approach_velocity_along_angle(float angle, float targetVelocity, float maxControlForce,
                                       bool positiveOnly = false);

    // Shorthand for approachVelocityAlongAngle with 0 and pi/2.
    void approach_x_velocity(float targetXVelocity, float maxControlForce);
    void approach_y_velocity(float targetYVelocity, float maxControlForce);

    void init(World& world);
    virtual void uninit();

    // Stores dt value for Lua calls.
    void set_timestep(float dt);

    // Integrates the ActorMovementController for dt and applies all
    // forces.
    [[nodiscard]] std::expected<void, StarException> tick_master(float dt);

    // Does not integrate, only tracks master state and updates non-networked
    // fields based on local data
    [[nodiscard]] std::expected<void, StarException> tick_slave(float dt);

    void set_ignore_physics_entities(Set<EntityId> ignorePhysicsEntities);
    // Transfers each world-space shape to the callback; false stops enumeration.
    using MovingCollisionCallback =
        std::function<std::expected<bool, StarException>(MovingCollisionId, CollisionKind, PolyF&&,
                                                         RectF const&)>;
    [[nodiscard]] std::expected<void, StarException>
    for_each_moving_collision(RectF const& region, MovingCollisionCallback const& callback);
protected:
    [[nodiscard]] std::expected<void, StarException> update_force_regions();
    [[nodiscard]] std::expected<void, StarException> update_liquid_percentage();
    // Force the onGround status when movement is controlled outside this controller.
    void set_on_ground(bool onGround);

    // True for an actionable force, even when velocity already matches its target.
    bool applied_force_region() const;
    // The collision correction applied during the most recent update, if any.
    Vec2F collision_correction() const;
    // Horizontal slope of the ground the collision body has collided with, if
    // any.
    Vec2F surface_slope() const;
    // Velocity of the surface that the body is resting on, if any
    Vec2F surface_velocity() const;

    [[nodiscard]] std::expected<std::reference_wrapper<World>, StarException> world();
protected:
    explicit MovementController(Root& root);
    [[nodiscard]] std::expected<void, StarException>
    initialize(MovementParameters const& parameters);
    // Actor bodies are initialized with mutable settings. Borrow the two
    // variable-size fields until the merge actually finds a change.
    void apply_body_parameters(MovementParameters const& scalars, std::optional<PolyF> const& shape,
                               std::optional<StringSet> const& categories);
    Root& root() const;
private:
    // The collision benchmark invokes the production solver without a substitute world.
    friend struct MovementCollisionBenchmarkAccess;
    friend class Projectile;
    Vec2F publish_position_(Vec2F position);
    void publish_velocity_(Vec2F current, Vec2F target);
    void accelerate_projectile_(float acceleration);
    friend class EntityMap;
    [[nodiscard]] std::expected<void, StarException> initialize_net_fields_();

    struct CollisionResult {
        Vec2F movement;
        Vec2F correction;
        std::optional<MovingCollisionId> surfaceMovingCollisionId;
        bool isStuck = false;
        bool onGround = false;
        Vec2F groundSlope;
        CollisionKind collisionKind = CollisionKind::Null;
    };

    struct CollisionSeparation {
        Vec2F correction;
        bool solutionFound = false;
        std::optional<MovingCollisionId> movingCollisionId;
        CollisionKind collisionKind = CollisionKind::Null;
    };

    struct CollisionPoly {
        PolyF poly;
        RectF polyBounds;
        Vec2F sortPosition;
        std::optional<MovingCollisionId> movingCollisionId;
        CollisionKind collisionKind = CollisionKind::Null;
        float sortDistance;
    };

    // Borrowed only during a synchronous solve, after the live world query.
    // No pose or candidate is valid across calls; only vertex capacity survives.
    struct CollisionWorkspace {
        PolyF checkBody;
        PolyF scratch;
    };
    CollisionWorkspace collisionWorkspace_;

    // A singleton terrain island has no shared dynamic member. Its solution
    // is speculative until the owner repeats the live candidate query.
    struct TerrainIsland {
        PolyF body;
        CollisionPoly terrain;
        Vec2F movement;
        float dt;
        float correction;
        std::optional<CollisionResult> result;
    };
    std::unique_ptr<TerrainIsland> island_;
    void solve_island_(Vec2F movement, float dt);
    std::optional<CollisionResult> take_island_(PolyF const& body, Vec2F movement, float dt,
                                                float correction);

    static CollisionKind max_or_null_collision_(CollisionKind a, CollisionKind b);
    [[nodiscard]] static std::expected<CollisionResult, StarException>
    collision_move_(List<CollisionPoly>& collisionPolys, PolyF const& body, Vec2F const& movement,
                    bool ignorePlatforms, bool enableSurfaceSlopeCorrection,
                    float maximumCorrection, float maximumPlatformCorrection, Vec2F sortCenter,
                    float dt, SimulationBatches const& batches, CollisionWorkspace& workspace);
    [[nodiscard]] static std::expected<CollisionSeparation, StarException>
    collision_separate_(List<CollisionPoly> const& collisionPolys, PolyF const& poly,
                        bool ignorePlatforms, float maximumPlatformCorrection, bool upward,
                        float separationTolerance, PolyF& scratch,
                        SimulationBatches const& batches);

    [[nodiscard]] static std::expected<void, StarException>
    validate_parameters_(MovementParameters const& parameters);
    void update_parameters_(bool refreshInterpolators);
    void update_position_interpolators_();

    [[nodiscard]] std::expected<void, StarException> query_collisions_(RectF const& region);
    [[nodiscard]] std::expected<void, StarException>
    apply_force_regions_(World& world, Vec2F const& pos, RectF const& bounds);

    // Projectile prototypes are immutable. A patch materializes private settings
    // once; actors already own mutable parameters and need no per-tick copy.
    std::variant<MovementParameters, std::shared_ptr<MovementParameters const>> parameters_;
    Root& root_;

    std::optional<std::reference_wrapper<World>> world_;

    Set<EntityId> ignorePhysicsEntities_;

    mutable MotionRow motion_;
    template <MotionScalar field>
    using Scalar = NetElementFloating<float, MotionRow::Scalar<field>>;
    template <MotionFlag field>
    using Flag = NetElementStoredBool<MotionRow::Flag<field>>;

    NetElementData<PolyF, MotionRow::Shape> collisionPoly_{MotionRow::Shape{motion_}};
    Scalar<MotionScalar::Mass> mass_{MotionRow::Scalar<MotionScalar::Mass>{motion_}};
    Scalar<MotionScalar::X> xPosition_{MotionRow::Scalar<MotionScalar::X>{motion_}};
    Scalar<MotionScalar::Y> yPosition_{MotionRow::Scalar<MotionScalar::Y>{motion_}};
    Scalar<MotionScalar::Vx> xVelocity_{MotionRow::Scalar<MotionScalar::Vx>{motion_}};
    Scalar<MotionScalar::Vy> yVelocity_{MotionRow::Scalar<MotionScalar::Vy>{motion_}};
    Scalar<MotionScalar::Rotation> rotation_{MotionRow::Scalar<MotionScalar::Rotation>{motion_}};

    Flag<MotionFlag::Colliding> colliding_{MotionRow::Flag<MotionFlag::Colliding>{motion_}};
    Flag<MotionFlag::Stuck> collisionStuck_{MotionRow::Flag<MotionFlag::Stuck>{motion_}};
    Flag<MotionFlag::NullColliding> nullColliding_{
        MotionRow::Flag<MotionFlag::NullColliding>{motion_}};
    NetElementData<std::optional<float>> stickingDirection_;
    Flag<MotionFlag::Grounded> onGround_{MotionRow::Flag<MotionFlag::Grounded>{motion_}};
    Flag<MotionFlag::ZeroG> zeroG_{MotionRow::Flag<MotionFlag::ZeroG>{motion_}};

    // Last committed medium and contact geometry. The grounded bit stays in
    // MotionRow; gravity is sampled at the live position, never carried over.
    struct Environment {
        LiquidLevel liquid;
        Vec2F correction;
        Vec2F slope;
        Vec2F surfaceVelocity;

        [[nodiscard]] std::expected<void, StarException>
        sample_liquid(World& world, Vec2F const& pos, RectF const& bounds);
        void begin_integration() {
            correction = {};
            slope = {1, 0};
        }
        Vec2F gravity_delta(float gravity, float dt, bool grounded, float sliding) const;
        Vec2F apply_drag(Vec2F velocity, MovementParameters const& params, float mass, float dt,
                         bool grounded, std::optional<float> staged) const;
    } environment_;

    NetElementData<std::optional<MovingCollisionId>> surfaceMovingCollision_;
    NetElementFloat xRelativeSurfaceMovingCollisionPosition_;
    NetElementFloat yRelativeSurfaceMovingCollisionPosition_;

    bool appliedForceRegion_ = false;
    Vec2F surfaceMovingCollisionPosition_;

    bool resting_;
    int restTicks_;
    float timeStep_;
    std::uint64_t presentationEpoch_ = 0;

    List<CollisionPoly> workingCollisions_;
    List<PolyF> collisionBuffers_;
};

}  // namespace Star

export module star.movement_controller;

export namespace Star {
using ::Star::MovementControllerExceptionTag;
using ::Star::MovementControllerException;
using ::Star::MovementParameters;
using ::Star::MovementController;
}  // namespace Star
