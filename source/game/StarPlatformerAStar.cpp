import std;
import star.format;
import star.performance;
import star.simulation_batches;
import star.a_star;
import star.hash;
import star.list;
import star.vector;
import star.rect;
import star.poly;
import star.math_common;
import star.world_geometry;
import star.collision_block;
import star.world;
import star.movement_controller;
import star.platformer_astar_types;
import star.actor_movement_controller;
import star.liquid_types;
import star.platformer_astar;

namespace Star { namespace platformer_a_star {

// The desired spacing between nodes:
float const NODE_GRANULARITY = 1.f;
float const SIMULATE_ARC_GRANULARITY = 0.5f;
// Per arc, independent of the A* node budget: bound changing states that
// never leave the rounded node without treating them as blocked.
unsigned constexpr MAX_ARC_STEPS = 4096;

float const DEFAULT_MAX_DISTANCE = 50.0f;
float const DEFAULT_SMALL_JUMP_MULTIPLIER = 0.75f;
float const DEFAULT_JUMP_DROP_X_MULTIPLIER = 0.125f;

float const DEFAULT_SWIM_COST = 40.0f;
float const DEFAULT_JUMP_COST = 3.0f;
float const DEFAULT_LIQUID_JUMP_COST = 10.0f;
float const DEFAULT_DROP_COST = 3.0f;

float const DEFAULT_MAX_LANDING_VELOCITY = -5.0f;

// Bounding boxes are shrunk slightly to work around floating point rounding
// errors.
float const BOUND_BOX_ROUNDING_ERROR_SCALING = 0.99f;

CollisionSet const COLLISION_SOLID{CollisionKind::Null, CollisionKind::Slippery,
                                   CollisionKind::Block};

CollisionSet const COLLISION_FLOOR_ONLY{CollisionKind::Null, CollisionKind::Block,
                                        CollisionKind::Slippery, CollisionKind::Platform};

CollisionSet const COLLISION_DYNAMIC{CollisionKind::Dynamic};

CollisionSet const COLLISION_ANY{CollisionKind::Null, CollisionKind::Platform,
                                 CollisionKind::Dynamic, CollisionKind::Slippery,
                                 CollisionKind::Block};

std::size_t PathFinder::NodeHash::operator()(Node const& node) const noexcept {
    auto hash = ValueHash<Vec2F>{}(node.position);
    if (node.velocity)
        hash_combine(hash, ValueHash<Vec2F>{}(*node.velocity));
    // Grid-aligned floats share low mantissa bits. Fold in high bits for
    // power-of-two buckets, keeping +0 and -0 equivalent.
    return hash ^ (hash >> 16);
}

PathFinder::Movement::Movement(ActorMovementParameters const& actor)
    : gravityEnabled(actor.gravityEnabled),
      gravityMultiplier(actor.gravityMultiplier),
      mass(actor.mass),
      airBuoyancy(actor.airBuoyancy),
      walkSpeed(actor.walkSpeed),
      runSpeed(actor.runSpeed),
      jumpSpeed(actor.airJumpProfile.jumpSpeed),
      minimumLiquidPercentage(actor.minimumLiquidPercentage) {
    if (actor.standingPoly)
        standingBounds = actor.standingPoly->bounding_box();
}

PathFinder::PathFinder(ConstructionKey, World& world, Vec2F searchFrom, Vec2F searchTo,
                       ActorMovementParameters const& movementParameters,
                       Parameters searchParameters)
    : world_(world),
      searchFrom_(searchFrom),
      searchTo_(searchTo),
      movementParams_(movementParameters),
      searchParams_(std::move(searchParameters)) {
    if (!searchParams_.boundBox && !movementParams_.standingBounds)
        return;

    RectF const& full =
        searchParams_.boundBox ? *searchParams_.boundBox : *movementParams_.standingBounds;
    RectF const scaledFull = full.scaled(BOUND_BOX_ROUNDING_ERROR_SCALING);
    auto const scaledVariant = [&scaledFull](std::optional<RectF> const& variant) {
        return variant ? variant->scaled(BOUND_BOX_ROUNDING_ERROR_SCALING) : scaledFull;
    };
    localBounds_.emplace(LocalBounds{
        .full = scaledFull,
        .drop = scaledVariant(searchParams_.droppingBoundBox),
        .stand = scaledVariant(searchParams_.standingBoundBox),
        .footOffset = full.y_min(),
    });
}

std::expected<std::shared_ptr<PathFinder>, StarException>
PathFinder::create(World& world, Vec2F searchFrom, Vec2F searchTo,
                   ActorMovementParameters const& movementParameters, Parameters searchParameters) {
    if (!searchParameters.boundBox && !movementParameters.standingPoly)
        return std::unexpected(
            MovementControllerException("PathFinder requires standingPoly or boundBox"));
    // The frontier allocates its node arena at start(). Don't build it for
    // requests that are cancelled, coalesced or solved as a flight corridor.
    return std::make_shared<PathFinder>(ConstructionKey{}, world, searchFrom, searchTo,
                                        movementParameters, std::move(searchParameters));
}

void PathFinder::begin_slice_() {
    // No callbacks into scripts during a slice. Between slices, even in the
    // same tick, terrain may have been edited or a sector replaced.
    for (auto& entry : terrain_)
        entry.reset();
    lastAcceleration_.reset();
    expanded_ = 0;
}

std::expected<std::optional<bool>, StarException>
PathFinder::explore(std::optional<unsigned> maxExploreNodes) {
    if (!scheduled_ || scheduled_->has_value())
        return scheduled_;
    performance::Span timing(performance::Metric::NavigationSearch);
    started_ = true;
    if (!astar_) {
        if (maxExploreNodes == 0)
            return std::nullopt;
        auto initialized = init_a_star_();
        if (!initialized)
            return std::unexpected(std::move(initialized.error()));
    }
    begin_slice_();
    auto outcome = astar_->explore(maxExploreNodes);
    if (performance::ENABLED)
        performance::counter(performance::Metric::NavigationNodes, expanded_);
    return outcome;
}

std::optional<Path> const& PathFinder::result() const {
    if (sharedPath_)
        return *sharedPath_;
    return astar_ ? astar_->result() : queuedPath_;
}

std::optional<Path> PathFinder::extract_result() {
    if (sharedPath_) {
        auto shared = std::move(sharedPath_);
        if (shared.use_count() == 1)
            return std::move(*shared);
        return *shared;
    }
    return astar_ ? astar_->extract_result() : std::exchange(queuedPath_, {});
}

std::shared_ptr<Path const> PathFinder::shared_result() const {
    if (!sharedPath_)
        return {};
    return {sharedPath_, std::addressof(**sharedPath_)};
}

std::expected<void, StarException> PathFinder::init_a_star_() {
    auto heuristicCostFn = [&self =
                                *this](Node const& fromNode,
                                       Node const& toNode) -> std::expected<double, StarException> {
        return self.heuristic_cost_(fromNode.position, toNode.position);
    };
    auto goalReachedFn = [&self = *this](Node const& node) -> std::expected<bool, StarException> {
        if (self.searchParams_.mustEndOnGround) {
            auto grounded = self.on_ground_(node.position);
            if (!grounded)
                return std::unexpected(std::move(grounded.error()));
            if (!*grounded || node.velocity.has_value())
                return false;
        }
        return self.distance_(node.position, self.searchTo_) < NODE_GRANULARITY;
    };
    auto neighborsFn = [&self = *this](Node const& node,
                                       List<Edge>& result) -> std::expected<void, StarException> {
        ++self.expanded_;
        auto generated = self.neighbors_(node, result);
        if (!generated)
            return std::unexpected(std::move(generated.error()));
        if (result.empty())
            return {};
        float const limit = self.searchParams_.maxDistance.value_or(DEFAULT_MAX_DISTANCE);
        bool const withinLimit = self.distance_(node.position, self.searchFrom_) <= limit;
        result.filter([&self, withinLimit, limit](Edge const& edge) {
            // Land starts at the simulated contact, not the node being expanded.
            return edge.action == Action::Land
                       ? self.distance_(edge.source.position, self.searchFrom_) <= limit
                       : withinLimit;
        });
        return {};
    };
    auto validateEndFn = [&self = *this](Edge const& edge) -> std::expected<bool, StarException> {
        if (!self.searchParams_.mustEndOnGround)
            return true;
        auto grounded = self.on_ground_(edge.target.position);
        if (!grounded)
            return std::unexpected(std::move(grounded.error()));
        return *grounded && edge.action != Action::Jump;
    };
    auto roundedFrom = round_to_node_(searchFrom_);
    if (!roundedFrom)
        return std::unexpected(std::move(roundedFrom.error()));
    auto roundedTo = round_to_node_(searchTo_);
    if (!roundedTo)
        return std::unexpected(std::move(roundedTo.error()));
    astar_.emplace(heuristicCostFn, neighborsFn, goalReachedFn, searchParams_.returnBest,
                   std::optional<Search::ValidateEndFunction>{validateEndFn},
                   searchParams_.maxFScore, searchParams_.maxNodesToSearch);
    return astar_->start(Node{*roundedFrom, {}}, Node{*roundedTo, {}});
}

float PathFinder::heuristic_cost_(Vec2F const& fromPosition, Vec2F const& toPosition) const {
    // This function is used to estimate the cost of travel between two nodes.
    // Underestimating the actual cost results in A* giving the optimal path.
    // Overestimating results in A* finding a non-optimal path, but terminating
    // more quickly when there is a route to the target.
    // We don't really care all that much about getting the optimal path as long
    // as we get one that looks feasible, so we deliberately overestimate here.
    Vec2F diff = world_.get().geometry().diff(fromPosition, toPosition);
    // Manhattan distance * 2:
    return 2.0f * (std::abs(diff[0]) + std::abs(diff[1]));
}

Edge PathFinder::default_cost_edge_(Action action, Node const& source, Node const& target) const {
    return Edge{distance_(source.position, target.position), action, Vec2F(0, 0), source, target};
}

std::expected<void, StarException> PathFinder::neighbors_(Node const& node,
                                                          List<Edge>& neighbors) const {
    if (node.velocity)
        return get_arc_neighbors_(node, neighbors);
    auto level = liquid_level_(node.position);
    if (!level)
        return std::unexpected(std::move(level.error()));
    if (in_liquid_(*level))
        return get_swimming_neighbors_(node, neighbors, *level);
    auto acc = acceleration_(node.position);
    if (!acc)
        return std::unexpected(std::move(acc.error()));
    if ((*acc)[1] == 0.0f)
        return get_flying_neighbors_(node, neighbors);
    auto grounded = on_ground_(node.position);
    if (!grounded)
        return std::unexpected(std::move(grounded.error()));
    if (!*grounded)
        return get_falling_neighbors_(node, neighbors);
    auto walking = get_walking_neighbors_(node, neighbors);
    if (!walking)
        return std::unexpected(std::move(walking.error()));
    auto solidGround = on_solid_ground_(node.position);
    if (!solidGround)
        return std::unexpected(std::move(solidGround.error()));
    if (!*solidGround) {
        auto drop = get_drop_neighbors_(node, neighbors, (*acc)[1]);
        if (!drop)
            return std::unexpected(std::move(drop.error()));
    }
    return get_jumping_neighbors_(node, neighbors,
                                  searchParams_.jumpCost.value_or(DEFAULT_JUMP_COST));
}

std::expected<void, StarException>
PathFinder::get_drop_neighbors_(Node const& node, List<Edge>& neighbors,
                                float verticalAcceleration) const {
    auto dropPosition = node.position + Vec2F(0, -1);
    // Platforms resting directly on solid surfaces cannot be dropped through.
    auto grounded = on_solid_ground_(dropPosition);
    if (!grounded)
        return std::unexpected(std::move(grounded.error()));
    if (!*grounded) {
        float dropCost = searchParams_.dropCost.value_or(DEFAULT_DROP_COST);
        float dropSpeed = verticalAcceleration * std::sqrt(2.0 / std::abs(verticalAcceleration));
        neighbors.push_back(Edge{dropCost, Action::Drop, Vec2F(0, 0), node,
                                 Node{dropPosition, Vec2F(0, dropSpeed)}});
    }
    return {};
}

std::expected<void, StarException>
PathFinder::get_walking_neighbors_in_direction_(Node const& node, List<Edge>& neighbors,
                                                RectF const& localBounds, float direction,
                                                Slope slope) const {
    auto const addNode = [&self = *this, &node, &neighbors](Node const& target) {
        neighbors.push_back(self.default_cost_edge_(Action::Walk, node, target));
    };
    auto const tileBoundsAt = [&localBounds](Vec2F const& position) {
        return RectI::integral(localBounds.translated(position));
    };

    // Uphill tests ground before clearance; flat and downhill do the reverse.
    if (slope == Slope::Up) {
        Vec2F const uphill = node.position + Vec2F(direction, 1);
        RectI const uphillBounds = tileBoundsAt(uphill);
        auto grounded = on_ground_(uphillBounds);
        if (!grounded)
            return std::unexpected(std::move(grounded.error()));
        if (*grounded) {
            auto valid = valid_position_(uphillBounds);
            if (!valid)
                return std::unexpected(std::move(valid.error()));
            if (*valid) {
                addNode(Node{uphill, {}});
                return {};
            }
        }
    }

    Vec2F forward = node.position + Vec2F(direction, 0);
    RectI const forwardBounds = tileBoundsAt(forward);
    auto forwardValid = valid_position_(forwardBounds);
    if (!forwardValid)
        return std::unexpected(std::move(forwardValid.error()));
    if (!*forwardValid)
        return {};
    auto grounded = on_ground_(forwardBounds);
    if (!grounded)
        return std::unexpected(std::move(grounded.error()));
    if (*grounded) {
        addNode(Node{forward, {}});
        return {};
    }

    if (slope == Slope::Down) {
        Vec2F const downhill = node.position + Vec2F(direction, -1);
        RectI const downhillBounds = tileBoundsAt(downhill);
        auto valid = valid_position_(downhillBounds);
        if (!valid)
            return std::unexpected(std::move(valid.error()));
        if (*valid) {
            auto downhillGrounded = on_ground_(downhillBounds);
            if (!downhillGrounded)
                return std::unexpected(std::move(downhillGrounded.error()));
            if (*downhillGrounded) {
                addNode(Node{downhill, {}});
                return {};
            }
        }
    }

    if (!movementParams_.standingBounds)
        return std::unexpected(
            MovementControllerException("PathFinder requires standingPoly for walking"));
    RectF const& rawBounds = *movementParams_.standingBounds;
    float const back = direction > 0 ? rawBounds.x_min() : rawBounds.x_max();
    forward[0] -= (1 - std::fmod(std::abs(back), 1.0f)) * direction;
    if (movementParams_.walkSpeed)
        addNode(Node{forward, Vec2F{std::copysign(*movementParams_.walkSpeed, direction), 0.0f}});
    if (movementParams_.runSpeed)
        addNode(Node{forward, Vec2F{std::copysign(*movementParams_.runSpeed, direction), 0.0f}});
    return {};
}

std::expected<void, StarException> PathFinder::get_walking_neighbors_(Node const& node,
                                                                      List<Edge>& neighbors) const {
    auto bounds = bound_box_(node.position);
    if (!bounds)
        return std::unexpected(std::move(bounds.error()));
    Vec2F const rightFoot(bounds->x_max(), bounds->y_min());
    Vec2F const leftFoot(bounds->x_min(), bounds->y_min());
    float const footHeight = std::round(bounds->y_min());
    Slope rightSlope = Slope::None;
    Slope leftSlope = Slope::None;

    auto const& world = world_.get();
    auto scanned =
        world.for_each_collision_block(ground_collision_rect_(RectI::integral(*bounds)).padded(1),
                                       [&](CollisionBlock const& block)
                                           -> std::expected<void, StarException> {
                                           for (std::size_t i = 0; i < block.poly.sides(); ++i) {
                                               if (rightSlope != Slope::None &&
                                                   leftSlope != Slope::None)
                                                   break;
                                               auto const side = block.poly.side(i);
                                               auto const sideDir = side.direction();
                                               if (sideDir[0] == 0 || sideDir[1] == 0)
                                                   continue;
                                               auto const& lower = side.min()[1] < side.max()[1]
                                                                       ? side.min()
                                                                       : side.max();
                                               auto const& upper = side.min()[1] > side.max()[1]
                                                                       ? side.min()
                                                                       : side.max();
                                               if (lower[1] != footHeight && upper[1] != footHeight)
                                                   continue;

                                               // Each direction locks in its own first match. The same foot is
                                               // used for uphill in one direction and downhill in the other.
                                               auto const matchSlope = [&](Vec2F const& foot,
                                                                           Slope& uphill,
                                                                           Slope& downhill) {
                                                   auto const& geometry = world.geometry();
                                                   if (uphill == Slope::None &&
                                                       std::abs(geometry.diff(foot, lower)[0]) <
                                                           0.5f)
                                                       uphill = Slope::Up;
                                                   if (downhill == Slope::None &&
                                                       std::abs(geometry.diff(foot, upper)[0]) <
                                                           0.5f)
                                                       downhill = Slope::Down;
                                               };
                                               float const rise =
                                                   (sideDir[1] / sideDir[0]) * NODE_GRANULARITY;
                                               if (rise > 0)
                                                   matchSlope(rightFoot, rightSlope, leftSlope);
                                               else if (rise < 0)
                                                   matchSlope(leftFoot, leftSlope, rightSlope);
                                           }
                                           return {};
                                       });
    if (!scanned)
        return std::unexpected(std::move(scanned.error()));

    RectF const& localBounds = localBounds_->full;
    auto right = get_walking_neighbors_in_direction_(node, neighbors, localBounds, NODE_GRANULARITY,
                                                     rightSlope);
    if (!right)
        return std::unexpected(std::move(right.error()));
    return get_walking_neighbors_in_direction_(node, neighbors, localBounds, -NODE_GRANULARITY,
                                               leftSlope);
}

namespace {
template <typename Callback>
concept arc_velocity_callback = requires(Callback& callback, Vec2F velocity) {
    { callback(std::move(velocity)) } -> std::same_as<std::expected<void, StarException>>;
};

template <arc_velocity_callback Callback>
std::expected<void, StarException>
for_each_arc_velocity(float yVelocity, std::optional<float> walkSpeed,
                      std::optional<float> runSpeed, Callback&& callback) {
    auto vertical = callback(Vec2F(0, yVelocity));
    if (!vertical)
        return std::unexpected(std::move(vertical.error()));
    if (walkSpeed) {
        auto right = callback(Vec2F(*walkSpeed, yVelocity));
        if (!right)
            return std::unexpected(std::move(right.error()));
        auto left = callback(Vec2F(-*walkSpeed, yVelocity));
        if (!left)
            return std::unexpected(std::move(left.error()));
    }
    if (runSpeed) {
        auto right = callback(Vec2F(*runSpeed, yVelocity));
        if (!right)
            return std::unexpected(std::move(right.error()));
        auto left = callback(Vec2F(-*runSpeed, yVelocity));
        if (!left)
            return std::unexpected(std::move(left.error()));
    }
    return {};
}
}  // namespace

std::expected<void, StarException> PathFinder::get_falling_neighbors_(Node const& node,
                                                                      List<Edge>& neighbors) const {
    auto position = round_to_node_(node.position);
    if (!position)
        return std::unexpected(std::move(position.error()));
    return for_each_arc_velocity(0.0f,
                                 searchParams_.enableWalkSpeedJumps ? movementParams_.walkSpeed
                                                                    : std::nullopt,
                                 movementParams_.runSpeed, [&](Vec2F velocity) {
                                     return simulate_arc_(node, *position, velocity, neighbors);
                                 });
}

std::expected<void, StarException>
PathFinder::get_jumping_neighbors_(Node const& node, List<Edge>& neighbors, float jumpCost) const {
    if (auto jumpSpeed = movementParams_.jumpSpeed) {
        auto addVelocity = [jumpCost, &node,
                            &neighbors](Vec2F velocity) -> std::expected<void, StarException> {
            neighbors.push_back(
                Edge{jumpCost, Action::Jump, velocity, node, {node.position, velocity}});
            return {};
        };
        auto walkSpeed =
            searchParams_.enableWalkSpeedJumps ? movementParams_.walkSpeed : std::nullopt;
        auto runSpeed = movementParams_.runSpeed;
        auto fullJump = for_each_arc_velocity(*jumpSpeed, walkSpeed, runSpeed, addVelocity);
        if (!fullJump)
            return std::unexpected(std::move(fullJump.error()));
        return for_each_arc_velocity(*jumpSpeed * searchParams_.smallJumpMultiplier.value_or(
                                                      DEFAULT_SMALL_JUMP_MULTIPLIER),
                                     walkSpeed, runSpeed, addVelocity);
    }
    return {};
}

std::expected<void, StarException>
PathFinder::get_swimming_neighbors_(Node const& node, List<Edge>& neighbors,
                                    float sourceLiquidLevel) const {
    // We assume when swimming that movement can be freely against gravity.
    auto flying = get_flying_neighbors_(node, neighbors);
    if (!flying)
        return std::unexpected(std::move(flying.error()));
    auto acc = acceleration_(node.position);
    if (!acc)
        return std::unexpected(std::move(acc.error()));
    if ((*acc)[1] != 0.0f && sourceLiquidLevel < 1.0f) {
        auto jumping =
            get_jumping_neighbors_(node, neighbors,
                                   searchParams_.liquidJumpCost.value_or(DEFAULT_LIQUID_JUMP_COST));
        if (!jumping)
            return std::unexpected(std::move(jumping.error()));
    }

    // Preserve generation order with a single write cursor; source-position
    // targets (including jumps) already passed the liquid check.
    float swimCost = searchParams_.swimCost.value_or(DEFAULT_SWIM_COST);
    auto kept = neighbors.begin();
    for (auto it = neighbors.begin(); it != neighbors.end(); ++it) {
        if (it->target.position != node.position) {
            auto liquid = in_liquid_(it->target.position);
            if (!liquid)
                return std::unexpected(std::move(liquid.error()));
            if (!*liquid)
                continue;
        }
        if (it->action == Action::Fly)
            it->action = Action::Swim;
        it->cost *= swimCost;
        if (kept != it)
            *kept = std::move(*it);
        ++kept;
    }
    neighbors.erase(kept, neighbors.end());
    return {};
}

std::expected<void, StarException> PathFinder::get_flying_neighbors_(Node const& node,
                                                                     List<Edge>& neighbors) const {
    auto roundedPosition = round_to_node_(node.position);
    if (!roundedPosition)
        return std::unexpected(std::move(roundedPosition.error()));
    for (int dx = -1; dx < 2; ++dx) {
        for (int dy = -1; dy < 2; ++dy) {
            Vec2F newPosition = *roundedPosition + Vec2F(dx, dy) * NODE_GRANULARITY;
            auto valid = valid_position_(newPosition);
            if (!valid)
                return std::unexpected(std::move(valid.error()));
            if (*valid)
                neighbors.push_back(default_cost_edge_(Action::Fly, node, Node{newPosition, {}}));
        }
    }
    return {};
}

std::expected<void, StarException> PathFinder::get_arc_neighbors_(Node const& node,
                                                                  List<Edge>& neighbors) const {
    if (!node.velocity)
        return std::unexpected(MovementControllerException("PathFinder arc requires velocity"));
    return simulate_arc_(node, node.position, *node.velocity, neighbors);
}

std::expected<Vec2F, StarException> PathFinder::acceleration_(Vec2F pos) const {
    if (lastAcceleration_ && lastAcceleration_->first == pos) {
        if (performance::ENABLED)
            performance::counter(performance::Metric::NavigationCacheHit, 1);
        return lastAcceleration_->second;
    }
    auto const& parameters = movementParams_;
    auto worldGravity = world_.get().gravity(pos);
    if (!worldGravity)
        return std::unexpected(std::move(worldGravity.error()));
    float gravity = *worldGravity * parameters.gravityMultiplier.value_or(1.0f);
    if (!parameters.gravityEnabled.value_or(true) || parameters.mass.value_or(0.0f) == 0.0f)
        gravity = 0.0f;
    float buoyancy = parameters.airBuoyancy.value_or(0.0f);
    return lastAcceleration_.emplace(pos, Vec2F(0, -gravity * (1.0f - buoyancy))).second;
}

std::expected<PathFinder::ArcCollision, StarException>
PathFinder::simulate_arc_collision_(Vec2F position, Vec2F velocity, float dt) const {
    // Use tile bounds, rather than expensive full collision resolution.
    Vec2F newPosition = position + velocity * dt;
    auto valid = valid_position_(newPosition);
    if (!valid)
        return std::unexpected(std::move(valid.error()));
    if (*valid)
        return ArcCollision{newPosition, false, false};
    auto horizontal = valid_position_(Vec2F(newPosition[0], position[1]));
    if (!horizontal)
        return std::unexpected(std::move(horizontal.error()));
    if (*horizontal)
        return ArcCollision{Vec2F(newPosition[0], position[1]), false, true};
    auto vertical = valid_position_(Vec2F(position[0], newPosition[1]), BoundBoxKind::Stand);
    if (!vertical)
        return std::unexpected(std::move(vertical.error()));
    if (*vertical)
        return ArcCollision{Vec2F(position[0], newPosition[1]), true, false};
    return ArcCollision{position, true, true};
}

std::expected<void, StarException> PathFinder::simulate_arc_(Node const& source, Vec2F position,
                                                             Vec2F velocity,
                                                             List<Edge>& neighbors) const {
    auto emitArc = [&](Vec2F const& targetPosition, Vec2F const& targetVelocity,
                       bool landed = false) {
        Node target{targetPosition, targetVelocity};
        neighbors.push_back(default_cost_edge_(Action::Arc, source, target));
        if (landed)
            neighbors.push_back(default_cost_edge_(Action::Land, target, Node{targetPosition, {}}));
    };

    bool initiallyVertical = velocity[0] == 0.0f;
    bool jumping = velocity[1] > 0.0f;
    float maxLandingVelocity =
        searchParams_.maxLandingVelocity.value_or(DEFAULT_MAX_LANDING_VELOCITY);

    auto accResult = acceleration_(position);
    if (!accResult)
        return std::unexpected(std::move(accResult.error()));
    Vec2F acc = *accResult;
    if (acc[1] == 0.0f)
        return {};

    // Simulate until the position rounds to a different node.
    auto startResult = round_to_node_(position);
    if (!startResult)
        return std::unexpected(std::move(startResult.error()));
    Vec2F start = *startResult;
    Vec2F rounded = start;
    unsigned steps = 0;
    while (rounded == start) {
        if (steps == MAX_ARC_STEPS)
            return std::unexpected(
                MovementControllerException::
                    format("PathFinder arc simulation exceeded its {}-step limit", MAX_ARC_STEPS));
        ++steps;

        Vec2F previousPosition = position;
        Vec2F previousVelocity = velocity;
        bool wasJumping = jumping;
        float speed = velocity.magnitude();
        float dt =
            std::fmin(0.2f, speed != 0.0f
                                ? SIMULATE_ARC_GRANULARITY / speed
                                : std::sqrt(SIMULATE_ARC_GRANULARITY * 2.0 * std::abs(acc[1])));

        auto simulated = simulate_arc_collision_(position, velocity, dt);
        if (!simulated)
            return std::unexpected(std::move(simulated.error()));
        position = simulated->position;
        auto roundedResult = round_to_node_(position);
        if (!roundedResult)
            return std::unexpected(std::move(roundedResult.error()));
        rounded = *roundedResult;

        if (simulated->collidedY) {
            if (!jumping) {
                // Landed.
                if (velocity[1] < maxLandingVelocity)
                    emitArc(rounded, velocity, true);
                return {};
            }
            auto grounded = on_ground_(rounded, BoundBoxKind::Stand);
            if (!grounded)
                return std::unexpected(std::move(grounded.error()));
            if (*grounded) {
                // Hit the ceiling and landed simultaneously. Allow tight gaps
                // without checking landing speed because tile polygons are rounded.
                emitArc(rounded, velocity, true);
                return {};
            }
            // Hit the ceiling.
            velocity[1] = 0.0f;
        } else if (simulated->collidedX) {
            // Hit a wall, just fall down
            velocity[0] = 0.0f;
            if (jumping) {
                velocity[1] = 0.0f;
                jumping = false;
            }
        }

        velocity += acc * dt;
        if (jumping && velocity[1] <= 0.0f) {
            // We've reached a peak in the jump and the entity can now choose to
            // change direction.
            std::optional<float> runSpeed = movementParams_.runSpeed;
            std::optional<float> walkSpeed = movementParams_.walkSpeed;
            float crawlMultiplier =
                searchParams_.jumpDropXMultiplier.value_or(DEFAULT_JUMP_DROP_X_MULTIPLIER);

            if (!initiallyVertical || searchParams_.enableVerticalJumpAirControl) {
                if (runSpeed)
                    emitArc(position, Vec2F(std::copysign(*runSpeed, velocity[0]), 0.0f));
                if (searchParams_.enableWalkSpeedJumps && walkSpeed) {
                    emitArc(position, Vec2F(std::copysign(*walkSpeed, velocity[0]), 0.0f));
                    emitArc(position,
                            Vec2F(std::copysign(*walkSpeed * crawlMultiplier, velocity[0]), 0.0f));
                }
            }
            // Only fall straight down if we were going straight up originally.
            if (initiallyVertical)
                emitArc(position, Vec2F(0.0f, 0.0f));
            return {};
        }

        // The rounded node can stay the same while an arc is still gaining speed.
        // Only a fixed point of the full simulation state rules out future motion.
        if (position == previousPosition && velocity == previousVelocity && jumping == wasJumping)
            return {};
    }

    if (!jumping) {
        if (velocity[1] < maxLandingVelocity) {
            auto grounded = on_ground_(rounded, BoundBoxKind::Stand);
            if (!grounded)
                return std::unexpected(std::move(grounded.error()));
            bool landed = *grounded;
            if (!landed) {
                auto liquid = in_liquid_(rounded);
                if (!liquid)
                    return std::unexpected(std::move(liquid.error()));
                landed = *liquid;
            }
            if (landed) {
                // Collision with platform
                emitArc(rounded, velocity, true);
                return {};
            }
        }
    }

    if constexpr (Star::DEBUG_ENABLED) {
        Star::star_assert_failed((velocity[1] != 0.0f));
    }
    emitArc(position, velocity);
    return {};
}

std::expected<bool, StarException> PathFinder::valid_position_(Vec2F pos,
                                                               BoundBoxKind boundKind) const {
    auto bounds = bound_box_(pos, boundKind);
    if (!bounds)
        return std::unexpected(std::move(bounds.error()));
    return valid_position_(RectI::integral(*bounds));
}

PathFinder::Probe& PathFinder::probe_(RectI const& bounds) const {
    auto hash = unsigned(bounds.x_min()) * 5u + unsigned(bounds.y_min());
    auto& probe = terrain_[hash % terrain_.size()];
    if (!probe || probe->bounds != bounds)
        probe.emplace(Probe{bounds, {}, {}, {}, {}});
    return *probe;
}

std::expected<bool, StarException> PathFinder::valid_position_(RectI const& tileBounds) const {
    auto& probe = probe_(tileBounds);
    if (probe.blocked) {
        if (performance::ENABLED)
            performance::counter(performance::Metric::NavigationCacheHit, 1);
        return !*probe.blocked;
    }
    auto collision = world_.get().rect_tile_collision(tileBounds, COLLISION_SOLID);
    if (!collision)
        return std::unexpected(std::move(collision.error()));
    probe.blocked = *collision;
    return !*collision;
}

std::expected<bool, StarException> PathFinder::on_ground_(Vec2F pos, BoundBoxKind boundKind) const {
    auto bounds = bound_box_(pos, boundKind);
    if (!bounds)
        return std::unexpected(std::move(bounds.error()));
    return on_ground_(RectI::integral(*bounds));
}

std::expected<bool, StarException> PathFinder::on_ground_(RectI const& tileBounds) const {
    auto& probe = probe_(tileBounds);
    if (probe.grounded) {
        if (performance::ENABLED)
            performance::counter(performance::Metric::NavigationCacheHit, 1);
        return *probe.grounded;
    }
    auto const groundRect = ground_collision_rect_(tileBounds);
    auto& world = world_.get();
    auto insideObject = world.rect_tile_collision(tileBounds, COLLISION_DYNAMIC);
    if (!insideObject)
        return std::unexpected(std::move(insideObject.error()));
    auto grounded =
        world.rect_tile_collision(groundRect, *insideObject ? COLLISION_FLOOR_ONLY : COLLISION_ANY);
    if (grounded && !*grounded && !*insideObject)
        grounded = world.rect_tile_collision(groundRect.translated(Vec2I(0, 1)), COLLISION_SOLID);
    if (grounded)
        probe.grounded = *grounded;
    return grounded;
}

std::expected<bool, StarException> PathFinder::on_solid_ground_(Vec2F pos) const {
    auto bounds = bound_box_(pos, BoundBoxKind::Drop);
    if (!bounds)
        return std::unexpected(std::move(bounds.error()));
    auto const tiles = RectI::integral(*bounds);
    auto& probe = probe_(tiles);
    if (probe.solidGround) {
        if (performance::ENABLED)
            performance::counter(performance::Metric::NavigationCacheHit, 1);
        return *probe.solidGround;
    }
    auto solid = world_.get().rect_tile_collision(ground_collision_rect_(tiles), COLLISION_SOLID);
    if (solid)
        probe.solidGround = *solid;
    return solid;
}

std::expected<float, StarException> PathFinder::liquid_level_(Vec2F pos) const {
    auto bounds = bound_box_(pos);
    if (!bounds)
        return std::unexpected(std::move(bounds.error()));
    auto& probe = probe_(RectI::integral(*bounds));
    if (probe.liquidPosition == pos) {
        if (performance::ENABLED)
            performance::counter(performance::Metric::NavigationCacheHit, 1);
        return probe.liquidLevel;
    }
    auto liquid = world_.get().liquid_level(*bounds);
    if (!liquid)
        return std::unexpected(std::move(liquid.error()));
    probe.liquidPosition = pos;
    probe.liquidLevel = liquid->level;
    return liquid->level;
}

bool PathFinder::in_liquid_(float level) const {
    return level >= movementParams_.minimumLiquidPercentage.value_or(0.5f);
}

std::expected<bool, StarException> PathFinder::in_liquid_(Vec2F pos) const {
    auto level = liquid_level_(pos);
    if (!level)
        return std::unexpected(std::move(level.error()));
    return in_liquid_(*level);
}

std::expected<RectF, StarException> PathFinder::bound_box_(Vec2F pos,
                                                           BoundBoxKind boundKind) const {
    if (!localBounds_)
        return std::unexpected(
            MovementControllerException("PathFinder requires standingPoly or boundBox"));
    if (boundKind == BoundBoxKind::Drop)
        return localBounds_->drop.translated(pos);
    if (boundKind == BoundBoxKind::Stand)
        return localBounds_->stand.translated(pos);
    return localBounds_->full.translated(pos);
}

RectI PathFinder::ground_collision_rect_(RectI const& tileBounds) {
    return RectI(Vec2I(tileBounds.x_min(), tileBounds.y_min() - 1),
                 Vec2I(tileBounds.x_max(), tileBounds.y_min()));
}

std::expected<Vec2F, StarException> PathFinder::round_to_node_(Vec2F pos) const {
    if (!localBounds_)
        return std::unexpected(
            MovementControllerException("PathFinder requires standingPoly or boundBox"));
    // Round Y relative to the unscaled feet so exact-height gaps retain their nodes.
    float const footOffset = localBounds_->footOffset;
    float const x = std::round(pos[0] / NODE_GRANULARITY) * NODE_GRANULARITY;
    float const y =
        std::round((pos[1] + footOffset) / NODE_GRANULARITY) * NODE_GRANULARITY - footOffset;
    return Vec2F(x, y);
}

bool PathFinder::same_movement(ActorMovementParameters const& a, ActorMovementParameters const& b) {
    return Movement(a) == Movement(b);
}

bool PathFinder::equivalent_(PathFinder const& other) const {
    return std::addressof(world_.get()) == std::addressof(other.world_.get()) &&
           searchFrom_ == other.searchFrom_ && searchTo_ == other.searchTo_ &&
           searchParams_ == other.searchParams_ && movementParams_ == other.movementParams_;
}

std::expected<std::optional<bool>, StarException>
NavigationQueue::poll(std::shared_ptr<PathFinder>& finder, unsigned rate) {
    if (!finder->scheduled_ || finder->scheduled_->has_value())
        return finder->scheduled_;
    if (!rate || finder->submitted_)
        return std::nullopt;
    // Only merge unstarted requests. Different search histories may have
    // observed different terrain. Bound the lookback for unrelated crowds.
    if (!finder->started_) {
        unsigned remaining = 32;
        for (auto i = pending_.rbegin(); i != pending_.rend() && remaining; ++i, --remaining) {
            if (i->rate == rate)
                if (auto shared = i->finder.lock();
                    shared && !shared->started_ && shared->equivalent_(*finder)) {
                    finder = std::move(shared);
                    if (performance::ENABLED)
                        performance::counter(performance::Metric::NavigationCacheHit, 1);
                    return std::nullopt;
                }
        }
    }
    finder->submitted_ = true;
    pending_.push_back({finder, rate});
    return std::nullopt;
}

namespace {
// A dry flight corridor consists of three lanes, with a portal every eight
// columns. Full centre spans require no local search. For an obstructed span
// retain all reachable exits, not just the one nearest the goal.
struct FlightCorridor {
    Vec2F start;
    float direction;
    unsigned length;
    std::array<unsigned char, 65> open{};
    std::array<int, 65> route{};

    bool solve() {
        std::array<unsigned, 65> reachable{};
        reachable[0] = 2;
        for (unsigned first = 1; first <= length; first += 8) {
            unsigned end = std::min(length, first + 7);
            unsigned common = reachable[first - 1];
            for (unsigned i = first; i <= end; ++i)
                common &= open[i];
            if (common & 2) {
                // From the centre every open lane is reachable in one step.
                for (unsigned i = first; i <= end; ++i)
                    reachable[i] = open[i];
            } else {
                for (unsigned i = first; i <= end; ++i) {
                    auto lanes = reachable[i - 1];
                    reachable[i] = open[i] & (lanes | lanes << 1 | lanes >> 1);
                    if (!reachable[i])
                        return false;
                }
            }
        }
        if (!(reachable[length] & 2))
            return false;
        for (unsigned i = length; i; --i) {
            auto lanes = reachable[i - 1];
            route[i - 1] = lanes & 2 ? 0 : (route[i] <= 0 && (lanes & 1) ? -1 : 1);
        }
        return true;
    }
};
}  // namespace

void NavigationQueue::advance(SimulationBatches batches, std::span<RectF const> windows) {
    if (pending_.empty())
        return;
    struct Job {
        std::shared_ptr<PathFinder> finder;
        unsigned allowance;
        std::optional<std::size_t> corridor;
    };
    std::vector<Job> jobs;
    std::vector<FlightCorridor> corridors;
    unsigned left = budget_;
    auto waiting = pending_.size();
    ++turn_;
    while (left && waiting) {
        --waiting;
        auto request = pending_.front();
        pending_.pop_front();
        auto finder = request.finder.lock();
        if (!finder)
            continue;
        // Defer remote intent, never the actor's physics, script or messages.
        // A visible endpoint wakes immediately. Limit consecutive deferrals
        // per request so a busy foreground cannot starve a remote search.
        if (!windows.empty() && request.sleeps < 3 && turn_ % 4) {
            auto geometry = finder->world_.get().geometry();
            auto visible = [&](RectF const& window) {
                for (auto pos : {finder->searchFrom_, finder->searchTo_}) {
                    auto hit =
                        geometry.rect_intersects_rect(window, RectF::with_center(pos, {2, 2}));
                    if (!hit || *hit)
                        return true;
                }
                return false;
            };
            if (!std::ranges::any_of(windows, visible)) {
                ++request.sleeps;
                pending_.push_back(request);
                continue;
            }
        }
        unsigned allowance = std::min({left, request.rate, 256u});
        left -= allowance;
        auto& job = jobs.emplace_back(Job{finder, allowance, {}});
        auto& f = *finder;
        auto const& p = f.searchParams_;
        // Only accelerate unconstrained horizontal flight. Walk, swim, jump,
        // seam crossings and limited searches retain the exact A* policy.
        if (f.started_ || f.movementParams_.gravityEnabled.value_or(true) || p.mustEndOnGround ||
            p.maxNodesToSearch || p.maxFScore)
            continue;
        auto start = f.round_to_node_(f.searchFrom_);
        if (!start || *start != f.searchFrom_ || (*start)[1] != f.searchTo_[1])
            continue;
        float dx = f.searchTo_[0] - (*start)[0];
        float n = std::abs(dx);
        if (!(n >= 8 && n <= 64 && n == std::floor(n) && n + 1 <= allowance &&
              n <= p.maxDistance.value_or(DEFAULT_MAX_DISTANCE)) ||
            f.distance_(*start, f.searchTo_) != n)
            continue;
        FlightCorridor grid{*start, std::copysign(1.f, dx), static_cast<unsigned>(n)};
        auto dry = [&](Vec2F position) {
            auto wet = f.in_liquid_(position);
            return wet && !*wet && f.acceleration_(position).has_value();
        };
        f.begin_slice_();
        if (!dry(*start))
            continue;
        for (unsigned i = 1; i <= grid.length; ++i) {
            for (int lane = -1; lane <= 1; ++lane) {
                Vec2F pos = grid.start + Vec2F(grid.direction * i, float(lane));
                auto valid = f.valid_position_(pos, PathFinder::BoundBoxKind::Full);
                if (valid && *valid && dry(pos))
                    grid.open[i] |= 1u << (lane + 1);
            }
        }
        job.corridor = corridors.size();
        corridors.push_back(grid);
    }
    if (performance::ENABLED && !pending_.empty())
        performance::counter(performance::Metric::NavigationDeferred, pending_.size());
    // Workers touch only detached lane masks. Publish in FIFO order after join.
    auto solve = [&](std::size_t first, std::size_t end,
                     std::size_t) -> std::expected<void, StarException> {
        for (auto i = first; i < end; ++i)
            if (!corridors[i].solve())
                corridors[i].length = 0;
        return {};
    };
    if (!corridors.empty() && !batches.shared_world().run_balanced(corridors.size(), 8, solve))
        (void)solve(0, corridors.size(), 0);
    for (auto& job : jobs) {
        auto& f = *job.finder;
        f.submitted_ = false;
        if (job.corridor && corridors[*job.corridor].length) {
            f.started_ = true;
            auto const& grid = corridors[*job.corridor];
            auto& path = f.queuedPath_.emplace();
            path.reserve(grid.length);
            Node previous{grid.start, {}};
            for (unsigned i = 1; i <= grid.length; ++i) {
                Node next{grid.start + Vec2F(grid.direction * i, float(grid.route[i])), {}};
                path.push_back(f.default_cost_edge_(Action::Fly, previous, next));
                previous = next;
            }
            f.scheduled_ = true;
        } else {
            f.scheduled_ = f.explore(job.allowance);
            if (f.astar_ && (!f.scheduled_ || f.scheduled_->has_value())) {
                f.queuedPath_ = f.astar_->extract_result();
                f.astar_.reset();
            }
        }
        // One reference belongs to this job. Ordinary single-consumer jobs
        // can transfer their path without allocating another control block.
        if (f.queuedPath_ && job.finder.use_count() > 2)
            f.sharedPath_ = std::make_shared<std::optional<Path>>(std::exchange(f.queuedPath_, {}));
    }
}

float PathFinder::distance_(Vec2F a, Vec2F b) const {
    return world_.get().geometry().diff(a, b).magnitude();
}
}}  // namespace Star::platformer_a_star
