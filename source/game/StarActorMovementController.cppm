module;
import std;
import star.string;
import star.format;
import star.json;
import star.id_map;
import star.game_types;
import star.poly;
import star.casting;
import star.data_stream;
import star.strong_typedef;
import star.list;
import star.vector;
import star.bi_map;
import star.a_star;

import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.collision_block;
import star.force_regions;
import star.physics_entity;
import star.movement_controller;
import star.platformer_astar_types;
import star.anchorable_entity;

import star.game_timers;

import star.net_element_basic_fields;

namespace Star {

class World;
class Root;

struct ActorMovementControllerExceptionTag {
    static constexpr std::string_view name() {
        return "ActorMovementControllerException";
    }
};
using ActorMovementControllerException =
    StarError<ActorMovementControllerExceptionTag, MovementControllerException>;

struct ActorJumpProfile {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, ActorJumpProfile& movementParameters);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, ActorJumpProfile const& movementParameters);

    ActorJumpProfile();
    [[nodiscard]] static std::expected<ActorJumpProfile, StarException> create(Json const& config);

    Json to_json() const;

    std::optional<float> jumpSpeed;
    std::optional<float> jumpControlForce;
    std::optional<float> jumpInitialPercentage;

    // If this is greater than 0.0, jump hold time is limited by this factor.
    std::optional<float> jumpHoldTime;
    // If this is greater than 0.0, then the total jump time for *all jumps in a
    // multi jump set* is limited by this factor.
    std::optional<float> jumpTotalHoldTime;

    std::optional<bool> multiJump;
    std::optional<float> reJumpDelay;
    std::optional<bool> autoJump;
    std::optional<bool> collisionCancelled;
};

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, ActorJumpProfile& movementParameters);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, ActorJumpProfile const& movementParameters);

// A not-quite superset of MovementParameters, with some fields from
// MovementParameters ignored because they make no sense, and other fields
// expanded out to different cases based on Actor specific things.
struct ActorMovementParameters {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, ActorMovementParameters& movementParameters);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, ActorMovementParameters const& movementParameters);

    // Load sensible defaults from a config file.
    [[nodiscard]] static std::expected<ActorMovementParameters, StarException>
    sensible_defaults(Root& root);

    // Construct parameters from config with only those specified in the config
    // set, if any.
    explicit ActorMovementParameters();
    [[nodiscard]] static std::expected<ActorMovementParameters, StarException>
    create(Json const& config);

    [[nodiscard]] std::expected<Json, StarException> to_json() const;

    // Merge the given set of movement parameters on top of this one, with any
    // set parameters in rhs overwriting the ones in this set.
    ActorMovementParameters merge(ActorMovementParameters const& rhs) const;
    void merge_from(ActorMovementParameters const& patch);
    void merge_from(ActorMovementParameters&& patch);

    std::optional<float> mass;
    std::optional<float> gravityMultiplier;
    std::optional<float> liquidBuoyancy;
    std::optional<float> airBuoyancy;
    std::optional<float> bounceFactor;
    std::optional<bool> stopOnFirstBounce;
    std::optional<bool> enableSurfaceSlopeCorrection;
    std::optional<float> slopeSlidingFactor;
    std::optional<float> maxMovementPerStep;
    std::optional<float> maximumCorrection;
    std::optional<float> speedLimit;

    std::optional<PolyF> standingPoly;
    std::optional<PolyF> crouchingPoly;

    std::optional<bool> stickyCollision;
    std::optional<float> stickyForce;

    std::optional<float> walkSpeed;
    std::optional<float> runSpeed;
    std::optional<float> flySpeed;

    std::optional<float> airFriction;
    std::optional<float> liquidFriction;

    std::optional<float> minimumLiquidPercentage;
    std::optional<float> liquidImpedance;

    std::optional<float> normalGroundFriction;
    std::optional<float> ambulatingGroundFriction;

    std::optional<float> groundForce;
    std::optional<float> airForce;
    std::optional<float> liquidForce;

    ActorJumpProfile airJumpProfile;
    ActorJumpProfile liquidJumpProfile;

    std::optional<float> fallStatusSpeedMin;
    std::optional<int> fallThroughSustainFrames;
    std::optional<float> maximumPlatformCorrection;
    std::optional<float> maximumPlatformCorrectionVelocityFactor;

    std::optional<StringSet> physicsEffectCategories;

    std::optional<float> groundMovementMinimumSustain;
    std::optional<float> groundMovementMaximumSustain;
    std::optional<float> groundMovementCheckDistance;

    std::optional<bool> collisionEnabled;
    std::optional<bool> frictionEnabled;
    std::optional<bool> gravityEnabled;

    std::optional<float> pathExploreRate;
};

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, ActorMovementParameters& movementParameters);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, ActorMovementParameters const& movementParameters);

// A set of normalized values that act as "modifiers" or "bonuses" to movement,
// and can be combined sensibly.  A modifier of 0.0 represents a 0% change, a
// modifier of 0.2 represents a 20% increase, and a modifier of -0.2 represents
// a 20% decrease.  Also includes some flags that disable functionality
// combined with logical OR.
struct ActorMovementModifiers {
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator>>(DataStream& ds, ActorMovementModifiers& movementModifiers);
    friend std::expected<std::reference_wrapper<DataStream>, StarException>
    operator<<(DataStream& ds, ActorMovementModifiers const& movementModifiers);

    explicit ActorMovementModifiers();
    [[nodiscard]] static std::expected<ActorMovementModifiers, StarException>
    create(Json const& config);

    Json to_json() const;

    // Combines each modifier value through addition.
    ActorMovementModifiers combine(ActorMovementModifiers const& rhs) const;

    float groundMovementModifier;
    float liquidMovementModifier;
    float speedModifier;
    float airJumpModifier;
    float liquidJumpModifier;

    bool runningSuppressed;
    bool jumpingSuppressed;
    // Suppresses left, right, down, crouch, jump, and fly controls
    bool movementSuppressed;
    bool facingSuppressed;
};

[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, ActorMovementModifiers& movementModifiers);
[[nodiscard]] std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, ActorMovementModifiers const& movementModifiers);

class ActorMovementController : public virtual MovementController {
    class ConstructionKey {
        friend class ActorMovementController;
        ConstructionKey() = default;
    public:
        ConstructionKey(ConstructionKey const&) = default;
    };
public:
    struct MotionIntent {
        struct Approach {
            Vec2F targetVelocity;
            float maxControlForce;
        };
        struct AxialApproach {
            float alongAngle;
            float targetVelocity;
            float maxControlForce;
            bool positiveOnly;
        };
        struct Commands {
            std::optional<Direction> move;
            std::optional<Direction> face;
            std::optional<Vec2F> fly;
            bool run = false;
            bool crouch = false;
            bool down = false;
            bool jump = false;
            bool forceJump = false;

            void suppress() {
                move.reset();
                fly.reset();
                run = crouch = down = jump = false;
            }
        } current;
        // Per-turn accumulators. Approach order and per-command velocity limits
        // are observable; clearing a turn retains the list capacity.
        float rotationRate = 0;
        Vec2F acceleration;
        Vec2F force;
        List<Approach> approaches;
        List<AxialApproach> axialApproaches;
        std::optional<ActorMovementParameters> parameters;
        ActorMovementModifiers modifiers;
        bool previousJump = false;
        bool previousDown = false;

        void commit() {
            previousJump = current.jump;
            previousDown = current.down;
        }
        void apply_forces(MovementController& body, float speedModifier) const;
        void clear();
    };
    MotionIntent const& motion_intent() const noexcept {
        return intent_;
    }

    ActorMovementController(ConstructionKey, Root& root);
    // Constructs an ActorMovementController with parameters loaded from sensible
    // defaults, and the given parameters (if any) applied on top of them.
    [[nodiscard]] static std::expected<std::shared_ptr<ActorMovementController>, StarException>
    create(Root& root, ActorMovementParameters const& parameters = ActorMovementParameters());

    void uninit() override;

    // Currently active parameters.
    ActorMovementParameters const& base_parameters() const;

    // Apply any set parameters from the given set on top of the current set.
    [[nodiscard]] std::expected<void, StarException>
    update_base_parameters(ActorMovementParameters const& parameters);

    // Reset the parameters from the sensible defaults, and apply the given
    // parameters (if any) on top of them.
    [[nodiscard]] std::expected<void, StarException>
    reset_base_parameters(ActorMovementParameters const& parameters = ActorMovementParameters());

    // Currently active modifiers.
    ActorMovementModifiers const& base_modifiers() const;

    // Combine the given modifiers with the already active modifiers.
    void update_base_modifiers(ActorMovementModifiers const& modifiers);

    // Reset all modifiers to the given values
    void reset_base_modifiers(ActorMovementModifiers const& modifiers = ActorMovementModifiers());

    // Stores and loads position, velocity, rotation, movingDirection,
    // facingDirection, and crouching
    [[nodiscard]] std::expected<Json, StarException> store_state() const;
    [[nodiscard]] std::expected<void, StarException> load_state(Json const& state);

    // Optionaly anchor this ActorMovementController to the given
    // AnchorableEntity.  position, rotation, and facing direction will be set
    // based on the entity anchor alone every tick, and on slaved
    // ActorMovementControllers it will be updated based on the actual slave-side
    // AnchorableEntity state.
    [[nodiscard]] std::expected<void, StarException>
    set_anchor_state(EntityAnchorState anchorState);
    [[nodiscard]] std::expected<void, StarException> reset_anchor_state();
    std::optional<EntityAnchorState> anchor_state() const;
    std::shared_ptr<EntityAnchor const> entity_anchor() const;

    // ActorMovementController position and rotation honor the entity anchor, if
    // an anchor is set.
    Vec2F position() const override;
    float rotation() const override;

    bool walking() const;
    bool running() const;
    Direction moving_direction() const;
    // Override only the existing network presentation field; local movement
    // direction, facing, velocity and physics remain unchanged.
    void set_network_moving_direction(std::optional<Direction> direction);
    Direction facing_direction() const;
    bool crouching() const;
    bool flying() const;
    bool falling() const;
    bool can_jump() const;
    bool jumping() const;
    // Slightly different than on_ground(), in that this is sustained for a few
    // extra frames of movement before it becomes false.
    bool ground_movement() const;
    bool liquid_movement() const;
    bool pathfinding() const;

    // Basic direct physics controls that can be called multiple times per
    // update and will be combined.
    void control_rotation(float rotationRate);
    void control_acceleration(Vec2F const& acceleration);
    void control_force(Vec2F const& force);
    void control_approach_velocity(Vec2F const& targetVelocity, float maxControlForce);
    void control_approach_velocity_along_angle(float angle, float targetVelocity,
                                               float maxControlForce, bool positiveOnly = false);
    void control_approach_x_velocity(float targetXvelocity, float maxControlForce);
    void control_approach_y_velocity(float targetYvelocity, float maxControlForce);

    // Apply ActorMovementParameters / ActorMovementModifiers only as long as
    // the controls are active.  Can be called multiple times per update and
    // will be combined.
    void control_parameters(ActorMovementParameters const& parameters);
    void control_modifiers(ActorMovementModifiers const& modifiers);

    // Higher level movement controls that use forces defined in the
    // ActorMovementParameters.  Calling more than once per update will override
    // previous calls.
    void control_move(Direction direction, bool run = true);
    void control_face(Direction direction);
    void control_down();
    void control_crouch();
    void control_jump(bool jumpEvenIfUnable = false);
    void control_fly(Vec2F const& velocity);

    // Advance one search step or collect the completed tick for this request.
    [[nodiscard]] std::expected<std::optional<bool>, StarException>
    path_move(Vec2F const& position,
              std::optional<platformer_a_star::Parameters> const& parameters = {});
    [[nodiscard]] std::expected<std::optional<bool>, StarException>
    control_path_move(Vec2F const& position, bool run = false,
                      std::optional<platformer_a_star::Parameters> const& parameters = {});

    // Used for user controller input.
    void set_move_speed_multiplier(float multiplier = 1.0f);

    // Clears all control data.
    void clear_controls();

    // Integrates the ActorMovementController and applies all
    // the control data and clears it for the next step.
    [[nodiscard]] std::expected<void, StarException> tick_master(float dt);

    [[nodiscard]] std::expected<void, StarException> tick_slave(float dt);
private:
    // Persistent motor state. Kinematics and contact flags remain exclusively
    // in the controller's registered motion row.
    struct Motor {
        int dropFrames = 0;
        float speedScale = 1;
        float targetX = 0;
        GameTimer reJump;
        std::optional<GameTimer> hold;
        GameTimer ground;

        void prepare(MotionIntent& intent, ActorMovementParameters const& parameters);
        bool probe_ground(ActorMovementParameters const& parameters, bool grounded, float dt);
        bool jump(MotionIntent const& intent, ActorJumpProfile const& profile,
                  ActorMovementModifiers const& modifiers, bool liquid, float impedance,
                  float correctionY, bool jumping, float dt, MovementController& body);
        void walk(MotionIntent const& intent, ActorMovementParameters const& parameters,
                  ActorMovementModifiers const& modifiers, bool running, bool liquid,
                  float impedance, float surfaceX, MovementController& body);
        std::optional<Direction> fly(Vec2F velocity, ActorMovementParameters const& parameters,
                                     ActorMovementModifiers const& modifiers, bool liquid,
                                     float impedance, MovementController& body);
    };

    class Navigation {
    public:
        bool pathfinding() const;
        std::optional<Direction> facing() const;
        void finish_tick();
        void cancel();
        void stop();
        void movement_changed(ActorMovementParameters const& before,
                              ActorMovementParameters const& after);

        // A probe advances the search but only a control schedules movement.
        [[nodiscard]] std::expected<std::optional<bool>, StarException>
        request(ActorMovementController& actor, Vec2F target,
                std::optional<platformer_a_star::Parameters> const& policy,
                std::optional<bool> run = {});
        // True when a path step replaced normal movement integration.
        [[nodiscard]] std::expected<bool, StarException>
        advance(ActorMovementController& actor, ActorMovementParameters const& parameters,
                ActorMovementModifiers const& modifiers, float dt);
    private:
        struct State;
        std::shared_ptr<State> state_;
    };

    [[nodiscard]] std::expected<void, StarException>
    apply_path_step_(ActorMovementParameters const& parameters, bool run,
                     std::optional<platformer_a_star::Action> action,
                     std::optional<Direction> pathFacing);
    [[nodiscard]] static std::expected<void, StarException>
    validate_motion_(ActorMovementParameters const& parameters);
    void apply_mc_parameters_(ActorMovementParameters const& parameters);
    [[nodiscard]] std::expected<void, StarException>
    drive_(World& world, MotionIntent& input, ActorMovementParameters const& parameters,
           ActorMovementModifiers const& modifiers, float dt);
    [[nodiscard]] std::expected<void, StarException>
    do_set_anchor_state_(std::optional<EntityAnchorState> anchorState);
    void set_moving_direction_(Direction direction);
    void finish_controls_();

    ActorMovementParameters baseParameters_;
    ActorMovementModifiers baseModifiers_;

    // State data

    NetElementBool walking_;
    NetElementBool running_;
    NetElementEnum<Direction> movingDirection_;
    std::optional<Direction> nativeMovingDirection_;
    NetElementEnum<Direction> facingDirection_;
    NetElementBool crouching_;
    NetElementBool flying_;
    NetElementBool falling_;
    NetElementBool canJump_;
    NetElementBool jumping_;
    NetElementBool groundMovement_;
    NetElementBool liquidMovement_;
    NetElementData<std::optional<EntityAnchorState>> anchorState_;
    std::shared_ptr<EntityAnchor const> entityAnchor_;

    MotionIntent intent_;
    Motor motor_;
    Navigation navigation_;
};

class PathController {
    friend class ActorMovementController;
public:
    PathController(World& world);

    // A changed search policy invalidates both an in-flight finder and a ready path.
    bool set_parameters(platformer_a_star::Parameters const& parameters);
    void reset();
    bool pathfinding() const;
    std::optional<Vec2F> target_position() const;
    std::optional<Direction> facing() const;
    std::optional<platformer_a_star::Action> current_action() const;

    // return true for reaching goal, false for failing to find path, nothing for running
    [[nodiscard]] std::expected<std::optional<bool>, StarException>
    find_path(ActorMovementController& movementController, Vec2F const& targetPosition);
    [[nodiscard]] std::expected<std::optional<bool>, StarException>
    move(ActorMovementController& movementController, ActorMovementParameters const& parameters,
         ActorMovementModifiers const& modifiers, bool run, float dt);
private:
    [[nodiscard]] std::expected<bool, StarException>
    validate_edge_(ActorMovementController& movementController, platformer_a_star::Edge const& edge,
                   bool& openingDoor);
    [[nodiscard]] std::expected<bool, StarException>
    moving_collision_(ActorMovementController& movementController, PolyF const& collisionPoly);
private:
    [[nodiscard]] std::expected<bool, StarException>
    on_ground_(ActorMovementController const& movementController, Vec2F const& position,
               CollisionSet const& collisionSet) const;

    std::reference_wrapper<World> world_;
    platformer_a_star::Parameters parameters_;
    // A door script can retire this controller while its edge is being validated.
    bool retired_ = false;

    // A tracked destination can have a pending search and a live route at
    // once. Replacing the search must not overwrite the live edge's clock.
    struct SearchTask {
        Vec2F start;
        Vec2F target;
        std::shared_ptr<platformer_a_star::PathFinder> finder;

        [[nodiscard]] std::expected<std::optional<bool>, StarException> advance(World& world,
                                                                                unsigned rate);
    };

    struct Route {
        struct Sample {
            Vec2F position;
            Vec2F velocity;
        };

        Vec2F target;
        // Only coalesced, completed queue entries are shared. Their frontier
        // is released before publication. Each actor owns its own cursor.
        std::variant<platformer_a_star::Path, std::shared_ptr<platformer_a_star::Path const>> storage;
        std::size_t index = 0;
        float timer = 0;
        bool openingDoor = false;

        platformer_a_star::Path const& edges() const;
        bool merge(Route const& previous);
        void prepend(platformer_a_star::Path prefix);
        std::optional<Sample> advance(Vec2F delta, Vec2F velocity, float mass,
                                      ActorMovementParameters const& parameters,
                                      ActorMovementModifiers const& modifiers, bool run, float dt);
    };
    bool reusable_(Vec2F target) const;
    std::optional<SearchTask> task_;
    std::optional<Route> route_;
    std::optional<Direction> controlFace_;
    PolyF collisionScratch_;
};

}  // namespace Star

export module star.actor_movement_controller;

export namespace Star {
using ::Star::ActorMovementControllerExceptionTag;
using ::Star::ActorMovementControllerException;
using ::Star::ActorJumpProfile;
using ::Star::ActorMovementParameters;
using ::Star::ActorMovementModifiers;
using ::Star::ActorMovementController;
using ::Star::PathController;
}  // namespace Star
