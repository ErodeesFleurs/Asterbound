module;
import std;
import star.format;
import star.a_star;
import star.list;
import star.vector;
import star.rect;
import star.world;
import star.simulation_batches;
import star.platformer_astar_types;
import star.actor_movement_controller;

namespace Star { namespace platformer_a_star {

class PathFinder {
    friend class NavigationQueue;
    class ConstructionKey {
        friend class PathFinder;
        ConstructionKey() = default;
    public:
        ConstructionKey(ConstructionKey const&) = default;
    };
public:
    [[nodiscard]] static std::expected<std::shared_ptr<PathFinder>, StarException>
    create(World& world, Vec2F searchFrom, Vec2F searchTo,
           ActorMovementParameters const& movementParameters,
           Parameters searchParameters = Parameters());

    PathFinder(ConstructionKey, World& world, Vec2F searchFrom, Vec2F searchTo,
               ActorMovementParameters const& movementParameters, Parameters searchParameters);

    PathFinder(PathFinder const&) = delete;
    PathFinder& operator=(PathFinder const&) = delete;

    [[nodiscard]] std::expected<std::optional<bool>, StarException>
    explore(std::optional<unsigned> maxExploreNodes = {});
    std::optional<Path> const& result() const;
    std::optional<Path> extract_result();
    // Coalesced queued searches publish immutable edges. Holding this lease
    // doesn't retain the finder, its world, or its probe storage.
    std::shared_ptr<Path const> shared_result() const;
    bool queued() const {
        return submitted_;
    }
    static bool same_movement(ActorMovementParameters const& a, ActorMovementParameters const& b);
private:
    enum class BoundBoxKind { Full, Drop, Stand };
    enum class Slope { None, Up, Down };

    struct LocalBounds {
        RectF full;
        RectF drop;
        RectF stand;
        float footOffset;
    };

    struct ArcCollision {
        Vec2F position;
        bool collidedX;
        bool collidedY;
    };

    [[nodiscard]] std::expected<void, StarException> init_a_star_();

    float heuristic_cost_(Vec2F const& fromPosition, Vec2F const& toPosition) const;
    Edge default_cost_edge_(Action action, Node const& source, Node const& target) const;
    [[nodiscard]] std::expected<void, StarException> neighbors_(Node const& node,
                                                                List<Edge>& neighbors) const;

    [[nodiscard]] std::expected<void, StarException>
    get_drop_neighbors_(Node const& node, List<Edge>& neighbors, float verticalAcceleration) const;
    [[nodiscard]] std::expected<void, StarException>
    get_walking_neighbors_in_direction_(Node const& node, List<Edge>& neighbors,
                                        RectF const& localBounds, float direction,
                                        Slope slope) const;
    [[nodiscard]] std::expected<void, StarException>
    get_walking_neighbors_(Node const& node, List<Edge>& neighbors) const;
    [[nodiscard]] std::expected<void, StarException>
    get_falling_neighbors_(Node const& node, List<Edge>& neighbors) const;
    [[nodiscard]] std::expected<void, StarException>
    get_jumping_neighbors_(Node const& node, List<Edge>& neighbors, float jumpCost) const;
    [[nodiscard]] std::expected<void, StarException>
    get_arc_neighbors_(Node const& node, List<Edge>& neighbors) const;
    [[nodiscard]] std::expected<void, StarException>
    get_swimming_neighbors_(Node const& node, List<Edge>& neighbors, float sourceLiquidLevel) const;
    [[nodiscard]] std::expected<void, StarException>
    get_flying_neighbors_(Node const& node, List<Edge>& neighbors) const;

    [[nodiscard]] std::expected<Vec2F, StarException> acceleration_(Vec2F pos) const;
    [[nodiscard]] std::expected<ArcCollision, StarException>
    simulate_arc_collision_(Vec2F position, Vec2F velocity, float dt) const;
    [[nodiscard]] std::expected<void, StarException>
    simulate_arc_(Node const& source, Vec2F position, Vec2F velocity, List<Edge>& neighbors) const;

    [[nodiscard]] std::expected<bool, StarException>
    valid_position_(Vec2F pos, BoundBoxKind boundKind = BoundBoxKind::Full) const;
    [[nodiscard]] std::expected<bool, StarException> valid_position_(RectI const& tileBounds) const;
    [[nodiscard]] std::expected<bool, StarException>
    on_ground_(Vec2F pos,
               BoundBoxKind boundKind =
                   BoundBoxKind::Full) const;  // Includes non-solids: platforms, objects, etc.
    [[nodiscard]] std::expected<bool, StarException> on_ground_(RectI const& tileBounds) const;
    [[nodiscard]] std::expected<bool, StarException>
    on_solid_ground_(Vec2F pos) const;  // Includes only solids
    [[nodiscard]] std::expected<float, StarException> liquid_level_(Vec2F pos) const;
    bool in_liquid_(float level) const;
    [[nodiscard]] std::expected<bool, StarException> in_liquid_(Vec2F pos) const;

    [[nodiscard]] std::expected<RectF, StarException>
    bound_box_(Vec2F pos, BoundBoxKind boundKind = BoundBoxKind::Full) const;
    static RectI ground_collision_rect_(RectI const& tileBounds);

    [[nodiscard]] std::expected<Vec2F, StarException> round_to_node_(Vec2F pos) const;
    float distance_(Vec2F a, Vec2F b) const;

    struct Probe {
        RectI bounds;
        std::optional<bool> blocked;
        std::optional<bool> grounded;
        std::optional<bool> solidGround;
        // Liquid coverage uses precise (not integral) translated bounds.
        std::optional<Vec2F> liquidPosition;
        float liquidLevel = 0;
    };
    Probe& probe_(RectI const& bounds) const;
    void begin_slice_();
    mutable std::array<std::optional<Probe>, 16> terrain_;
    mutable std::optional<std::pair<Vec2F, Vec2F>> lastAcceleration_;
    mutable unsigned expanded_ = 0;
    bool submitted_ = false;
    bool started_ = false;
    std::expected<std::optional<bool>, StarException> scheduled_{std::nullopt};
    bool equivalent_(PathFinder const& other) const;
    // A queued route can outlive the search when several actors share it.
    std::optional<Path> queuedPath_;
    std::shared_ptr<std::optional<Path>> sharedPath_;
    std::reference_wrapper<World> world_;
    Vec2F searchFrom_;
    Vec2F searchTo_;
    // Capture only data read by the solver. No polygon storage, controller
    // effects or script-owned state is needed by a queued search.
    struct Movement {
        explicit Movement(ActorMovementParameters const& actor);
        bool operator==(Movement const&) const = default;
        std::optional<bool> gravityEnabled;
        std::optional<float> gravityMultiplier;
        std::optional<float> mass;
        std::optional<float> airBuoyancy;
        std::optional<float> walkSpeed;
        std::optional<float> runSpeed;
        std::optional<float> jumpSpeed;
        std::optional<float> minimumLiquidPercentage;
        std::optional<RectF> standingBounds;
    };
    Movement movementParams_;
    Parameters searchParams_;
    struct NodeHash {
        std::size_t operator()(Node const& node) const noexcept;
    };
    using Search = a_star::Search<Edge, Node, NodeHash>;
    std::optional<Search> astar_;
    std::optional<LocalBounds> localBounds_;
};

// Controllers own searches. Resetting the last controller cancels a request
// without an unregister callback into a world that may already be closing.
class NavigationQueue {
public:
    explicit NavigationQueue(unsigned budget) : budget_(budget) {}
    [[nodiscard]] std::expected<std::optional<bool>, StarException>
    poll(std::shared_ptr<PathFinder>& finder, unsigned rate);
    bool pending() const {
        return !pending_.empty();
    }
    void advance(SimulationBatches batches, std::span<RectF const> windows = {});
private:
    struct Request {
        std::weak_ptr<PathFinder> finder;
        unsigned rate;
        unsigned sleeps = 0;
    };
    std::deque<Request> pending_;
    unsigned budget_;
    unsigned turn_ = 0;
};
}}  // namespace Star::platformer_a_star

export module star.platformer_astar;

export namespace Star::platformer_a_star {
using ::Star::platformer_a_star::PathFinder;
using ::Star::platformer_a_star::NavigationQueue;
}  // namespace Star::platformer_a_star
