module;
import std;
import star.format;

import star.vector;
import star.rect;
import star.a_star;

namespace Star { namespace platformer_a_star {

class PathFinder;
class NavigationQueue;

struct Node {
    friend bool operator==(Node const& a, Node const& b) = default;
    bool operator<(Node const& other) const;

    Vec2F position;
    std::optional<Vec2F> velocity;  // Only valid when jumping/falling
};

enum class Action { Walk, Jump, Arc, Drop, Swim, Fly, Land };

struct Edge {
    float cost;
    Action action;
    Vec2F jumpVelocity;
    Node source;
    Node target;
};

using Path = a_star::Path<Edge>;

struct Parameters {
    friend bool operator==(Parameters const& lhs, Parameters const& rhs) = default;

    // Maximum distance from the start node to search for a path to the target
    // node
    std::optional<float> maxDistance;
    // If true, returns the path to the closest node to the target found, if a
    // path to the target itself could not be found.
    // Otherwise, find_path will return a None value.
    bool returnBest{false};
    // If true, end the path only on ground
    bool mustEndOnGround{false};
    // If true, allows jumps to have the entity's walk speed as horizontal
    // velocity
    bool enableWalkSpeedJumps{false};
    // if true, allows perfectly vertical jumps to change horizontal velocity at
    // the peak
    bool enableVerticalJumpAirControl{false};
    // Multiplies the cost of edges going through liquids. Can be used to
    // penalize or promote paths involving swiming.
    std::optional<float> swimCost;
    // The cost of jump edges.
    std::optional<float> jumpCost;
    // The cost of jump edges that start in liquids.
    std::optional<float> liquidJumpCost;
    // The cost of dropping through a platform.
    std::optional<float> dropCost;
    // If set, will be the default bounding box, otherwise will use
    // movementParameters.standingPoly.
    std::optional<RectF> boundBox;
    // The bound box used for checking if the entity can stand at a position
    // Should be thinner than the full bound box
    std::optional<RectF> standingBoundBox;
    // The bound box used for checking if the entity can drop at a position
    // Should be wider than the full bound box
    std::optional<RectF> droppingBoundBox;
    // Pathing simulates jump arcs for two Y velocities: 1.0 * jumpSpeed and
    // small_jump_multiplier * jumpSpeed. This value should be in the range
    // 0 < small_jump_multiplier < 1.0
    std::optional<float> smallJumpMultiplier;
    // Mid-jump, at the peak, entities can choose to change horizontal velocity.
    // The velocities they can switch to are runSpeed, walkSpeed, and
    // (walkSpeed * jump_drop_x_multiplier). The purpose of the latter option is to
    // make a vertical drop (if 0) or disable dropping (if 1). Inbetween values
    // can be used to make less angular-looking arcs.
    std::optional<float> jumpDropXMultiplier;
    // If provided, the following fields can be supplied to put a limit on how
    // long find_path calls can take:
    std::optional<double> maxFScore;
    std::optional<unsigned> maxNodesToSearch;
    // Upper bound on the (negative) velocity that entities can land on
    // platforms
    // and ledges with. This is used to ensure there is a small amount of
    // clearance
    // over ledges to improve the scripts' chances of landing the same way we
    // simulated the jump.
    std::optional<float> maxLandingVelocity;
};

[[nodiscard]] std::expected<std::string_view, StarException> action_name(Action action);

inline bool Node::operator<(Node const& other) const {
    if (position == other.position)
        return velocity < other.velocity;
    return position < other.position;
}

}}  // namespace Star::platformer_a_star

export module star.platformer_astar_types;

export namespace Star::platformer_a_star {
using ::Star::platformer_a_star::Action;
using ::Star::platformer_a_star::action_name;
using ::Star::platformer_a_star::Edge;
using ::Star::platformer_a_star::Node;
using ::Star::platformer_a_star::Parameters;
using ::Star::platformer_a_star::Path;
using ::Star::platformer_a_star::PathFinder;
using ::Star::platformer_a_star::NavigationQueue;
}  // namespace Star::platformer_a_star
