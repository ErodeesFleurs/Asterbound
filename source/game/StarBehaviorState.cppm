module;

import std;
import star.string;
import star.list;
import star.map;
import star.format;
import star.json;
import star.game_types;
import star.lua;

import star.behavior_database;

namespace Star {

struct BehaviorExceptionTag {
    static constexpr std::string_view name() {
        return "BehaviorException";
    }
};
using BehaviorException = StarError<BehaviorExceptionTag, StarException>;

class Blackboard {
public:
    explicit Blackboard(LuaTable luaContext);

    [[nodiscard]] std::expected<LuaValue, StarException> get(NodeParameterType type,
                                                             String const& key) const;
    [[nodiscard]] std::expected<void, StarException> set(NodeParameterType type, String const& key,
                                                         LuaValue value);

    [[nodiscard]] std::expected<LuaTable, StarException>
    parameters(StringMap<NodeParameter> const& parameters, std::uint64_t nodeId);
    void retain_parameters(std::uint64_t nodeId);
    void release_parameters(std::uint64_t nodeId);
    [[nodiscard]] std::expected<void, StarException> set_output(ActionNode const& node,
                                                                LuaTable const& output);

    // Only the owning behavior advances epochs. A failed run leaves the old keys pending.
    void begin_ephemerals();
    [[nodiscard]] std::expected<void, StarException> clear_ephemerals();
private:
    using BoardKey = std::pair<NodeParameterType, String>;

    template <typename Key>
    requires(std::same_as<Key, LuaValue> || std::same_as<Key, int>)
    struct Input {
        std::uint64_t nodeId;
        LuaTable table;
        Key key;
    };
    struct Subscribers {
        // Keep the Lua string as a value so notifications push its registry handle directly.
        std::vector<Input<LuaValue>> fields;
        std::vector<Input<int>> components;
    };
    struct Slot {
        LuaValue value;
        std::shared_ptr<Subscribers> subscribers;
    };
    struct ParameterTable {
        LuaTable table;
        std::vector<BoardKey> sources;
        std::size_t owners = 0;
    };

    static Subscribers& writable_subscribers_(std::shared_ptr<Subscribers>& subscribers);
    LuaTable luaContext_;
    std::array<StringMap<Slot>, NODE_PARAMETER_TYPE_NAMES.size()> buckets_;
    HashMap<std::uint64_t, ParameterTable> parameters_;
    std::set<BoardKey> ephemeral_;
    std::set<BoardKey> pendingEphemeral_;
};

enum class NodeStatus { Invalid, Success, Failure, Running };

class BehaviorState {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    BehaviorState(ConstructionKey, std::shared_ptr<BehaviorTree const> tree, LuaTable context,
                  std::optional<std::weak_ptr<Blackboard>> board);
    ~BehaviorState();
    [[nodiscard]] static std::expected<std::shared_ptr<BehaviorState>, StarException>
    create(std::shared_ptr<BehaviorTree const> tree, LuaTable context,
           std::optional<std::weak_ptr<Blackboard>> board = {});

    [[nodiscard]] std::expected<NodeStatus, StarException> run(float dt);
    void clear();

    std::weak_ptr<Blackboard> blackboard() const;
private:
    // Only functions explicitly marked by the supplying script are synchronous.
    enum class Policy { Script, Invert, Fail, Succeed, Optional };
    struct Function {
        LuaFunction script;
        std::variant<Policy, LuaFunction> execution = Policy::Script;
    };
    struct NodeState;
    struct ActionTarget {
        std::string script;
        std::string func;
    };
    struct ActionState {
        LuaThread thread;
        // Only a profiled runFunction that suspends needs a persistent label.
        std::unique_ptr<ActionTarget> target;
    };
    struct SimpleDecorator {
        Policy policy;
        std::unique_ptr<NodeState> child;
    };
    struct DecoratorState {
        LuaThread thread;
        std::unique_ptr<NodeState> child;
    };
    struct CursorState {
        std::size_t index = 0;
        std::unique_ptr<NodeState> child;
    };
    struct BranchState {
        std::unique_ptr<NodeState[]> children;
        std::size_t index = 0;
    };
    struct NodeState {
        std::variant<std::monostate, ActionState, SimpleDecorator, DecoratorState, CursorState,
                     BranchState>
            value;
        bool empty() const {
            return std::holds_alternative<std::monostate>(value);
        }
        void clear() {
            value.emplace<std::monostate>();
        }
    };

    using NodeResult = std::expected<NodeStatus, StarException>;
    struct Binding {
        LuaTable parameters;
        std::reference_wrapper<Function const> function;
    };
    [[nodiscard]] std::expected<std::reference_wrapper<Binding const>, StarException>
    resolve_parameters_(Blackboard& board, String const& name,
                        StringMap<NodeParameter> const& inputs, std::uint64_t nodeId,
                        std::optional<Binding>& transient);
    [[nodiscard]] std::expected<LuaThread, StarException> node_thread_(LuaFunction const& function);

    [[nodiscard]] NodeResult run_node_(BehaviorNode const& node, NodeState& state);
    [[nodiscard]] NodeResult run_child_(BehaviorNode const& node,
                                        std::unique_ptr<NodeState>& child);
    [[nodiscard]] NodeResult run_branch_(List<std::shared_ptr<BehaviorNode const>> const& children,
                                         BranchState& branch, std::size_t index);
    [[nodiscard]] NodeResult execute_(ActionNode const& node, NodeState& state);
    [[nodiscard]] NodeResult execute_(DecoratorNode const& node, NodeState& state);
    [[nodiscard]] NodeResult execute_(CompositeNode const& node, NodeState& state);
    [[nodiscard]] NodeResult execute_(SequenceNode const& node, NodeState& state);
    [[nodiscard]] NodeResult execute_(SelectorNode const& node, NodeState& state);
    [[nodiscard]] NodeResult execute_(ParallelNode const& node, NodeState& state);
    [[nodiscard]] NodeResult execute_(DynamicNode const& node, NodeState& state);
    [[nodiscard]] NodeResult execute_(RandomizeNode const& node, NodeState& state);
    [[nodiscard]] NodeResult run_serial_(List<std::shared_ptr<BehaviorNode const>> const& children,
                                         NodeState& state, NodeStatus stop, NodeStatus exhausted);

    std::shared_ptr<BehaviorTree const> tree_;
    NodeState rootState_;
    LuaTable luaContext_;
    std::shared_ptr<Blackboard> ownedBoard_;
    std::weak_ptr<Blackboard> board_;
    StringMap<Function> functions_;
    // Every key owns one subscription. A child tree may cache its own function,
    // but must not keep a borrowed board's parameter table alive.
    using FunctionRef = std::reference_wrapper<Function const>;
    HashMap<std::uint64_t, std::variant<std::monostate, FunctionRef, Binding>> bindings_;

    float lastDt_ = 0;
    bool running_ = false;
    bool clearRequested_ = false;
};

}  // namespace Star

export module star.behavior_state;

export namespace Star {
using ::Star::Blackboard;
using ::Star::BehaviorState;
using ::Star::BehaviorExceptionTag;
using ::Star::BehaviorException;
using ::Star::NodeStatus;
}  // namespace Star
