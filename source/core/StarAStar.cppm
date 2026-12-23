module;

import std;
import star.list;
import star.map;
import star.block_allocator;
import star.format;

namespace Star::a_star {

struct Score {
    double gScore = std::numeric_limits<double>::max();
    double hScore = 0;
    double fScore = std::numeric_limits<double>::max();
};

template <typename Node>
concept search_node = std::copyable<Node> && requires(Node const& left, Node const& right) {
    { left < right } -> std::convertible_to<bool>;
};

template <typename Edge, typename Node>
concept search_edge_for = search_node<Node> && std::copyable<Edge> && requires(Edge const& edge) {
    { edge.cost } -> std::convertible_to<double>;
    { edge.source } -> std::convertible_to<Node>;
    { edge.target } -> std::convertible_to<Node>;
};

template <std::copyable Edge>
using Path = List<Edge>;

// Opt in only when hashing respects ordering equivalence. Search still uses
// the winning edge payload, and partial-path validators observe node order.
template <typename Edge, typename Node, typename NodeHash = void>
requires search_edge_for<Edge, Node>
class Search {
public:
    using HeuristicFunction =
        std::function<std::expected<double, StarException>(Node const&, Node const&)>;
    using NeighborFunction =
        std::function<std::expected<void, StarException>(Node const&, List<Edge>&)>;
    using GoalFunction = std::function<std::expected<bool, StarException>(Node const&)>;
    using ValidateEndFunction = std::function<std::expected<bool, StarException>(Edge const&)>;

    Search(HeuristicFunction heuristicCost, NeighborFunction getAdjacent, GoalFunction goalReached,
           bool returnBestIfFailed = false, std::optional<ValidateEndFunction> validateEnd = {},
           std::optional<double> maxFScore = {}, std::optional<unsigned> maxNodesToSearch = {})
        : heuristicCost_(std::move(heuristicCost)),
          getAdjacent_(std::move(getAdjacent)),
          goalReached_(std::move(goalReached)),
          returnBestIfFailed_(returnBestIfFailed),
          validateEnd_(std::move(validateEnd)),
          maxFScore_(maxFScore),
          maxNodesToSearch_(maxNodesToSearch) {}

    Search(Search const& other)
        : heuristicCost_(other.heuristicCost_),
          getAdjacent_(other.getAdjacent_),
          goalReached_(other.goalReached_),
          returnBestIfFailed_(other.returnBestIfFailed_),
          validateEnd_(other.validateEnd_),
          maxFScore_(other.maxFScore_),
          maxNodesToSearch_(other.maxNodesToSearch_),
          goal_(other.goal_),
          nodes_(other.nodes_, NodeAllocator{}),
          openHeap_(other.openHeap_),
          closedCount_(other.closedCount_),
          earlyExploration_(other.earlyExploration_),
          outcome_(other.outcome_),
          result_(other.result_) {
        // A copy owns a separate pool. Rebind even stale candidates in place:
        // rebuilding the heap could change the order of equal scores.
        auto rebind = [this](ScoredNode& candidate) {
            candidate.entry = std::ref(*nodes_.find(candidate.entry.get().first));
        };
        for (auto& candidate : openHeap_)
            rebind(candidate);
        if (earlyExploration_)
            rebind(*earlyExploration_);
    }

    Search& operator=(Search const& other) {
        if (this != &other)
            *this = Search(other);
        return *this;
    }
    Search(Search&& other)
        : heuristicCost_(std::move(other.heuristicCost_)),
          getAdjacent_(std::move(other.getAdjacent_)),
          goalReached_(std::move(other.goalReached_)),
          returnBestIfFailed_(other.returnBestIfFailed_),
          validateEnd_(std::exchange(other.validateEnd_, std::nullopt)),
          maxFScore_(std::exchange(other.maxFScore_, std::nullopt)),
          maxNodesToSearch_(std::exchange(other.maxNodesToSearch_, std::nullopt)),
          goal_(std::exchange(other.goal_, std::nullopt)),
          nodes_(std::move(other.nodes_)),
          openHeap_(std::move(other.openHeap_)),
          neighbors_(std::move(other.neighbors_)),
          closedCount_(std::exchange(other.closedCount_, 0)),
          earlyExploration_(std::exchange(other.earlyExploration_, std::nullopt)),
          outcome_(std::exchange(other.outcome_, std::optional<bool>{false})),
          result_(std::exchange(other.result_, std::nullopt)) {}

    Search& operator=(Search&& other) {
        if (this != &other) {
            heuristicCost_ = std::move(other.heuristicCost_);
            getAdjacent_ = std::move(other.getAdjacent_);
            goalReached_ = std::move(other.goalReached_);
            returnBestIfFailed_ = other.returnBestIfFailed_;
            validateEnd_ = std::exchange(other.validateEnd_, std::nullopt);
            maxFScore_ = std::exchange(other.maxFScore_, std::nullopt);
            maxNodesToSearch_ = std::exchange(other.maxNodesToSearch_, std::nullopt);
            goal_ = std::exchange(other.goal_, std::nullopt);
            nodes_ = std::move(other.nodes_);
            openHeap_ = std::move(other.openHeap_);
            neighbors_ = std::move(other.neighbors_);
            closedCount_ = std::exchange(other.closedCount_, 0);
            earlyExploration_ = std::exchange(other.earlyExploration_, std::nullopt);
            outcome_ = std::exchange(other.outcome_, std::optional<bool>{false});
            result_ = std::exchange(other.result_, std::nullopt);
        }
        return *this;
    }

    // A nested call cannot invalidate the active callback's node or neighbors.
    // Only errors propagated by the callback become sticky for the outer search.
    [[nodiscard]] std::expected<void, StarException> start(Node startNode, Node goalNode) {
        if (active_)
            return std::unexpected(StarException("Cannot restart an active AStar search"));
        CallScope scope(active_);
        goal_ = std::move(goalNode);
        openHeap_.clear();
        earlyExploration_.reset();
        nodes_.clear();
        neighbors_.clear();
        closedCount_ = 0;
        outcome_ = std::optional<bool>{};
        result_.reset();
        if (!heuristicCost_)
            return fail_(StarException("AStar search requires a heuristic callback"));
        auto heuristic = heuristicCost_(startNode, *goal_);
        if (!heuristic)
            return fail_(std::move(heuristic.error()));
        auto position = nodes_.try_emplace(std::move(startNode)).first;
        position->second = NodeMeta{Score{0, *heuristic, *heuristic}, {}, 1, NodeState::Open};
        earlyExploration_ = ScoredNode{*heuristic, 1, std::ref(*position)};
        return {};
    }

    // nullopt means pending, true means reached goal, false means exhausted or
    // limited, even when a closest partial result exists. Terminal outcomes and
    // errors repeat until start(). A budget counts queue candidates, including
    // stale entries; the legacy total limit remains closedCount_ > *maxNodesToSearch_.
    [[nodiscard]] std::expected<std::optional<bool>, StarException>
    explore(std::optional<unsigned> maxExploreNodes = {}) {
        if (active_)
            return std::unexpected(StarException("Cannot reenter an active AStar search"));
        if (!outcome_ || outcome_->has_value())
            return outcome_;
        CallScope scope(active_);
        while (true) {
            if ((maxNodesToSearch_ && closedCount_ > *maxNodesToSearch_) ||
                (openHeap_.empty() && !earlyExploration_))
                return finish_partial_();
            if (maxExploreNodes) {
                if (*maxExploreNodes == 0)
                    return std::nullopt;
                --*maxExploreNodes;
            }
            auto current = pop_next_();
            auto& [key, currentMeta] = current.entry.get();
            if (currentMeta.state != NodeState::Open || currentMeta.revision != current.revision)
                continue;
            // Equivalent ordered keys need not have identical payloads. Expand
            // the winning edge's target, not the first key inserted in the map.
            auto const& node = currentMeta.cameFrom ? target_node_(*currentMeta.cameFrom) : key;
            if (!goalReached_)
                return fail_(StarException("AStar search requires a goal callback"));
            auto reached = goalReached_(node);
            if (!reached)
                return fail_(std::move(reached.error()));
            if (*reached) {
                result_ = reconstruct_path_(currentMeta);
                outcome_ = true;
                return true;
            }
            currentMeta.state = NodeState::Closed;
            ++closedCount_;
            neighbors_.clear();
            if (!getAdjacent_)
                return fail_(StarException("AStar search requires a neighbor callback"));
            auto generated = getAdjacent_(node, neighbors_);
            if (!generated)
                return fail_(std::move(generated.error()));
            for (auto& edge : neighbors_) {
                auto [position, inserted] = nodes_.try_emplace(edge.target);
                auto& target = position->second;
                if (target.state == NodeState::Closed)
                    continue;
                double gScore = currentMeta.score.gScore + edge.cost;
                if (!inserted && !(gScore < target.score.gScore))
                    continue;
                if (!heuristicCost_)
                    return fail_(StarException("AStar search requires a heuristic callback"));
                auto heuristic = heuristicCost_(edge.target, *goal_);
                if (!heuristic)
                    return fail_(std::move(heuristic.error()));
                target.score = Score{gScore, *heuristic, gScore + *heuristic};
                target.cameFrom = std::move(edge);
                ++target.revision;
                target.state = NodeState::Pruned;
                if (maxFScore_ && target.score.fScore > *maxFScore_)
                    continue;
                target.state = NodeState::Open;
                ScoredNode next{target.score.fScore, target.revision, std::ref(*position)};
                if (next.fScore <= current.fScore) {
                    if (!earlyExploration_) {
                        earlyExploration_ = std::move(next);
                        continue;
                    }
                    if (earlyExploration_->fScore > next.fScore) {
                        enqueue_(std::move(*earlyExploration_));
                        earlyExploration_ = std::move(next);
                        continue;
                    }
                }
                enqueue_(std::move(next));
            }
        }
    }

    std::optional<Path<Edge>> const& result() const {
        return result_;
    }
    std::optional<Path<Edge>> extract_result() {
        return std::exchange(result_, std::nullopt);
    }

    [[nodiscard]] std::expected<std::reference_wrapper<std::optional<Path<Edge>> const>,
                                StarException>
    find_path(Node startNode, Node goalNode) {
        auto started = start(std::move(startNode), std::move(goalNode));
        if (!started)
            return std::unexpected(std::move(started.error()));
        auto explored = explore();
        if (!explored)
            return std::unexpected(std::move(explored.error()));
        return std::cref(result_);
    }
private:
    struct CallScope {
        explicit CallScope(bool& flag) : active(flag) {
            active = true;
        }
        ~CallScope() {
            active = false;
        }
        bool& active;
    };

    enum class NodeState { Pruned, Open, Closed };
    struct NodeMeta {
        Score score;
        std::optional<Edge> cameFrom;
        std::size_t revision = 0;
        NodeState state = NodeState::Pruned;
    };
    using NodeEntry = std::pair<Node const, NodeMeta>;
    // A short search should not retain a thousand full predecessor records.
    using NodeAllocator = BlockAllocator<NodeEntry, 64>;

    struct ScoredNode {
        bool operator<(ScoredNode const& other) const {
            return fScore > other.fScore;
        }
        double fScore;
        std::size_t revision;
        // Both indices preserve entries on growth, and NodeAllocator propagates
        // on move assignment. Only the score and revision are snapshots.
        std::reference_wrapper<NodeEntry> entry;
    };

    static decltype(auto) target_node_(Edge const& edge) {
        if constexpr (std::same_as<std::remove_cvref_t<decltype(edge.target)>, Node>)
            return (edge.target);
        else
            return Node(edge.target);
    }

    std::unexpected<StarException> fail_(StarException error) {
        outcome_ = std::unexpected(std::move(error));
        return std::unexpected(outcome_.error());
    }

    void enqueue_(ScoredNode node) {
        openHeap_.push_back(std::move(node));
        std::push_heap(openHeap_.begin(), openHeap_.end());
    }

    ScoredNode pop_next_() {
        if (earlyExploration_) {
            auto current = std::move(*earlyExploration_);
            earlyExploration_.reset();
            return current;
        }
        std::pop_heap(openHeap_.begin(), openHeap_.end());
        auto current = std::move(openHeap_.back());
        openHeap_.pop_back();
        return current;
    }

    std::expected<std::optional<bool>, StarException> finish_partial_() {
        if (returnBestIfFailed_) {
            double bestScore = std::numeric_limits<double>::max();
            std::optional<std::reference_wrapper<NodeMeta>> bestNode;
            auto consider = [&](NodeMeta& metadata) -> std::expected<void, StarException> {
                if (validateEnd_ && metadata.cameFrom) {
                    if (!*validateEnd_)
                        return std::unexpected(
                            StarException("AStar search requires a callable end validator"));
                    auto valid = (*validateEnd_)(*metadata.cameFrom);
                    if (!valid)
                        return std::unexpected(std::move(valid.error()));
                    if (!*valid)
                        return {};
                }
                if (metadata.score.hScore < bestScore) {
                    bestScore = metadata.score.hScore;
                    bestNode = std::ref(metadata);
                }
                return {};
            };
            if constexpr (std::is_void_v<NodeHash>) {
                for (auto& [node, metadata] : nodes_) {
                    if (metadata.state == NodeState::Closed)
                        if (auto result = consider(metadata); !result)
                            return fail_(std::move(result.error()));
                }
            } else {
                // Pay for ordering only on exhausted searches requesting a
                // partial result. Never let hash iteration select a tied end.
                std::vector<std::reference_wrapper<NodeEntry>> closed;
                closed.reserve(closedCount_);
                for (auto& entry : nodes_)
                    if (entry.second.state == NodeState::Closed)
                        closed.emplace_back(entry);
                std::sort(closed.begin(), closed.end(),
                          [](auto a, auto b) { return a.get().first < b.get().first; });
                for (NodeEntry& entry : closed)
                    if (auto result = consider(entry.second); !result)
                        return fail_(std::move(result.error()));
            }
            if (bestNode)
                result_ = reconstruct_path_(bestNode->get());
        }
        outcome_ = false;
        return false;
    }

    Path<Edge> reconstruct_path_(NodeMeta& last) {
        Path<Edge> path;
        auto current = std::ref(last);
        while (auto& edge = current.get().cameFrom) {
            // A landing edge may start at a contact emitted in the same batch,
            // not at the expanded node. Follow the explicit source at finish.
            auto source = nodes_.find(edge->source);
            path.push_back(std::move(*edge));
            if (source == nodes_.end())
                break;
            current = std::ref(source->second);
        }
        std::reverse(path.begin(), path.end());
        return path;
    }

    HeuristicFunction heuristicCost_;
    NeighborFunction getAdjacent_;
    GoalFunction goalReached_;
    bool returnBestIfFailed_;
    bool active_ = false;
    std::optional<ValidateEndFunction> validateEnd_;
    std::optional<double> maxFScore_;
    std::optional<unsigned> maxNodesToSearch_;
    std::optional<Node> goal_;
    struct Equivalent {
        bool operator()(Node const& a, Node const& b) const {
            return !(a < b) && !(b < a);
        }
    };
    std::conditional_t<std::is_void_v<NodeHash>,
                       Map<Node, NodeMeta, std::less<Node>, NodeAllocator>,
                       StableHashMap<Node, NodeMeta, NodeHash, Equivalent, NodeAllocator>>
        nodes_;
    std::vector<ScoredNode> openHeap_;
    List<Edge> neighbors_;
    std::size_t closedCount_ = 0;
    std::optional<ScoredNode> earlyExploration_;
    std::expected<std::optional<bool>, StarException> outcome_;
    std::optional<Path<Edge>> result_;
};

}  // namespace Star::a_star

export module star.a_star;

export namespace Star::a_star {
using ::Star::a_star::Path;
using ::Star::a_star::Score;
using ::Star::a_star::Search;
using ::Star::a_star::search_edge_for;
using ::Star::a_star::search_node;
}  // namespace Star::a_star
