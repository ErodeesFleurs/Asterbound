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

template <typename Edge, typename Node>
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

    Search(Search const&) = default;
    Search& operator=(Search const&) = default;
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

    // Callbacks run synchronously and must not reenter this search. start resets
    // paths and sticky callback failures while retaining owned scratch capacity.
    [[nodiscard]] std::expected<void, StarException> start(Node startNode, Node goalNode) {
        goal_ = std::move(goalNode);
        nodes_.clear();
        openHeap_.clear();
        neighbors_.clear();
        closedCount_ = 0;
        earlyExploration_.reset();
        outcome_ = std::optional<bool>{};
        result_.reset();
        if (!heuristicCost_)
            return fail_(StarException("AStar search requires a heuristic callback"));
        auto heuristic = heuristicCost_(startNode, *goal_);
        if (!heuristic)
            return fail_(std::move(heuristic.error()));
        auto position = nodes_.try_emplace(startNode).first;
        position->second = NodeMeta{Score{0, *heuristic, *heuristic}, {}, 1, NodeState::Open};
        enqueue_(ScoredNode{*heuristic, 1, std::move(startNode)});
        return {};
    }

    // nullopt means pending, true means reached goal, false means exhausted or
    // limited, even when a closest partial result exists. Terminal outcomes and
    // errors repeat until start(). A budget counts queue candidates, including
    // stale entries; the legacy total limit remains closedCount_ > *maxNodesToSearch_.
    [[nodiscard]] std::expected<std::optional<bool>, StarException>
    explore(std::optional<unsigned> maxExploreNodes = {}) {
        if (!outcome_ || outcome_->has_value())
            return outcome_;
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
            auto& currentMeta = nodes_.find(current.node)->second;
            if (currentMeta.state != NodeState::Open || currentMeta.revision != current.revision)
                continue;
            auto currentScore = currentMeta.score;
            if (!goalReached_)
                return fail_(StarException("AStar search requires a goal callback"));
            auto reached = goalReached_(current.node);
            if (!reached)
                return fail_(std::move(reached.error()));
            if (*reached) {
                result_ = reconstruct_path_(current.node);
                outcome_ = true;
                return true;
            }
            currentMeta.state = NodeState::Closed;
            ++closedCount_;
            neighbors_.clear();
            if (!getAdjacent_)
                return fail_(StarException("AStar search requires a neighbor callback"));
            auto generated = getAdjacent_(current.node, neighbors_);
            if (!generated)
                return fail_(std::move(generated.error()));
            for (auto const& edge : neighbors_) {
                auto [position, inserted] = nodes_.try_emplace(edge.target);
                auto& target = position->second;
                if (target.state == NodeState::Closed)
                    continue;
                double gScore = currentScore.gScore + edge.cost;
                if (!inserted && !(gScore < target.score.gScore))
                    continue;
                if (!heuristicCost_)
                    return fail_(StarException("AStar search requires a heuristic callback"));
                auto heuristic = heuristicCost_(edge.target, *goal_);
                if (!heuristic)
                    return fail_(std::move(heuristic.error()));
                target.score = Score{gScore, *heuristic, gScore + *heuristic};
                target.cameFrom = edge;
                ++target.revision;
                target.state = NodeState::Pruned;
                if (maxFScore_ && target.score.fScore > *maxFScore_)
                    continue;
                target.state = NodeState::Open;
                ScoredNode next{target.score.fScore, target.revision, edge.target};
                if (next.fScore <= currentScore.fScore) {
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
    enum class NodeState { Pruned, Open, Closed };
    struct ScoredNode {
        bool operator<(ScoredNode const& other) const {
            return fScore > other.fScore;
        }
        double fScore;
        std::size_t revision;
        Node node;
    };
    struct NodeMeta {
        Score score;
        std::optional<Edge> cameFrom;
        std::size_t revision = 0;
        NodeState state = NodeState::Pruned;
    };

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
            std::optional<std::reference_wrapper<Node const>> bestNode;
            for (auto const& [node, metadata] : nodes_) {
                if (metadata.state != NodeState::Closed)
                    continue;
                if (validateEnd_ && metadata.cameFrom) {
                    if (!*validateEnd_)
                        return fail_(
                            StarException("AStar search requires a callable end validator"));
                    auto valid = (*validateEnd_)(*metadata.cameFrom);
                    if (!valid)
                        return fail_(std::move(valid.error()));
                    if (!*valid)
                        continue;
                }
                if (metadata.score.hScore < bestScore) {
                    bestScore = metadata.score.hScore;
                    bestNode = std::cref(node);
                }
            }
            if (bestNode)
                result_ = reconstruct_path_(bestNode->get());
        }
        outcome_ = false;
        return false;
    }

    Path<Edge> reconstruct_path_(Node const& node) const {
        Path<Edge> path;
        auto position = nodes_.find(node);
        while (position != nodes_.end() && position->second.cameFrom) {
            auto const& edge = *position->second.cameFrom;
            path.push_back(edge);
            position = nodes_.find(edge.source);
        }
        std::reverse(path.begin(), path.end());
        return path;
    }

    HeuristicFunction heuristicCost_;
    NeighborFunction getAdjacent_;
    GoalFunction goalReached_;
    bool returnBestIfFailed_;
    std::optional<ValidateEndFunction> validateEnd_;
    std::optional<double> maxFScore_;
    std::optional<unsigned> maxNodesToSearch_;
    std::optional<Node> goal_;
    Map<Node, NodeMeta, std::less<Node>, BlockAllocator<std::pair<Node const, NodeMeta>, 1024>>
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
