import std;
import star.lua_root;
import star.root;
import star.string;
import star.list;
import star.performance;
import star.format;
import star.output_proxy;
import star.json;
import star.game_types;
import star.lua;
import star.random;
import star.lua_game_converters;
import star.behavior_database;
import star.behavior_state;
import star.algorithm;
namespace Star {

namespace {
static_assert(
    [] {
        for (std::size_t i = 0; i < NODE_PARAMETER_TYPE_NAMES.size(); ++i)
            if (std::to_underlying(NODE_PARAMETER_TYPE_NAMES[i].first) != i)
                return false;
        return true;
    }(),
    "Blackboard buckets require dense parameter types");

BehaviorException invalid_parameter_type(NodeParameterType type) {
    return BehaviorException(
        Star::format("Invalid blackboard parameter type {}", std::to_underlying(type)));
}
}  // namespace

Blackboard::Blackboard(LuaTable luaContext) : luaContext_(std::move(luaContext)) {}

Blackboard::Subscribers&
Blackboard::writable_subscribers_(std::shared_ptr<Subscribers>& subscribers) {
    if (!subscribers)
        subscribers = std::make_shared<Subscribers>();
    else if (subscribers.use_count() != 1)
        subscribers = std::make_shared<Subscribers>(*subscribers);
    return *subscribers;
}

std::expected<void, StarException> Blackboard::set(NodeParameterType type, String const& key,
                                                   LuaValue value) {
    auto index = std::to_underlying(type);
    if (index >= buckets_.size())
        return std::unexpected(invalid_parameter_type(type));
    performance::counter(performance::Metric::BoardWrites, 1);
    auto& bucket = buckets_[index];
    bool clearing = std::holds_alternative<LuaNilType>(value);
    auto slot = clearing ? bucket.find(key) : bucket.try_emplace(key).first;
    if (slot == bucket.end())
        return {};
    // A nil value can still have live subscribers. A Lua __newindex may grow
    // this bucket, retire nodes or overwrite this very key during delivery.
    auto snapshot = slot->second.subscribers;
    if (!snapshot) {
        if (clearing)
            bucket.erase(slot);
        else
            slot->second.value = std::move(value);
        return {};
    }
    slot->second.value = value;
    for (auto const& input : snapshot->fields) {
        auto updated = input.table.set(input.key, value);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }
    for (auto const& input : snapshot->components) {
        auto updated = input.table.set(input.key, value);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }
    return {};
}

std::expected<LuaValue, StarException> Blackboard::get(NodeParameterType type,
                                                       String const& key) const {
    auto index = std::to_underlying(type);
    if (index >= buckets_.size())
        return std::unexpected(invalid_parameter_type(type));
    performance::counter(performance::Metric::BoardReads, 1);
    auto const& bucket = buckets_[index];
    auto slot = bucket.find(key);
    return slot == bucket.end() ? LUA_NIL : slot->second.value;
}

std::expected<LuaTable, StarException>
Blackboard::parameters(StringMap<NodeParameter> const& parameters, std::uint64_t nodeId) {
    if (auto found = parameters_.find(nodeId); found != parameters_.end())
        return found->second.table;
    auto created = luaContext_.engine().create_table();
    if (!created)
        return std::unexpected(std::move(created.error()));
    LuaTable table = std::move(*created);

    struct PendingInput {
        BoardKey source;
        LuaTable table;
        std::variant<LuaString, int> key;
    };
    std::vector<PendingInput> pending;
    for (auto const& [field, parameter] : parameters) {
        auto const& [type, binding] = parameter;
        auto index = std::to_underlying(type);
        if (index >= buckets_.size())
            return std::unexpected(invalid_parameter_type(type));
        if (std::holds_alternative<String>(binding)) {
            auto const& key = std::get<String>(binding);
            auto fieldKey = luaContext_.engine().create_string(field);
            if (!fieldKey)
                return std::unexpected(std::move(fieldKey.error()));
            auto initial = get(type, key);
            if (!initial)
                return std::unexpected(std::move(initial.error()));
            if (!std::holds_alternative<LuaNilType>(*initial)) {
                auto updated = table.set(*fieldKey, *initial);
                if (!updated)
                    return std::unexpected(std::move(updated.error()));
            }
            pending.push_back({{type, key}, table, std::move(*fieldKey)});
            continue;
        }

        Json const& value = std::get<Json>(binding);
        if (value.is_null())
            continue;
        if (type != NodeParameterType::Vec2) {
            auto updated = table.set(field, value);
            if (!updated)
                return std::unexpected(std::move(updated.error()));
            continue;
        }
        auto vector = value.array_ptr();
        if (!vector)
            return std::unexpected(std::move(vector.error()));
        if ((*vector)->size() < 2)
            return std::unexpected(BehaviorException(
                Star::format("Vec2 parameter must contain at least two elements for key {}",
                             field)));
        auto componentTable = luaContext_.engine().create_table();
        if (!componentTable)
            return std::unexpected(std::move(componentTable.error()));
        for (int i = 0; i < 2; ++i) {
            auto const& component = (**vector)[i];
            if (component.is_type(Json::Type::String)) {
                auto key = component.as<String>();
                if (!key)
                    return std::unexpected(std::move(key.error()));
                auto initial = get(NodeParameterType::Number, *key);
                if (!initial)
                    return std::unexpected(std::move(initial.error()));
                if (!std::holds_alternative<LuaNilType>(*initial)) {
                    auto updated = componentTable->set(i + 1, *initial);
                    if (!updated)
                        return std::unexpected(std::move(updated.error()));
                }
                pending.push_back(
                    {{NodeParameterType::Number, std::move(*key)}, *componentTable, i + 1});
            } else {
                auto updated = componentTable->set(i + 1, component);
                if (!updated)
                    return std::unexpected(std::move(updated.error()));
            }
        }
        auto updated = table.set(field, *componentTable);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }

    // No Lua calls or fallible conversions after this point.
    auto [entry, inserted] = parameters_.try_emplace(nodeId, ParameterTable{table, {}});
    if (!inserted)
        return entry->second.table;
    auto& sources = entry->second.sources;
    sources.reserve(pending.size());
    for (auto& input : pending) {
        auto& bucket = buckets_[std::to_underlying(input.source.first)];
        auto& subscribers = writable_subscribers_(bucket[input.source.second].subscribers);
        if (std::holds_alternative<LuaString>(input.key))
            subscribers.fields.push_back(
                {nodeId, std::move(input.table), std::move(std::get<LuaString>(input.key))});
        else
            subscribers.components.push_back(
                {nodeId, std::move(input.table), std::get<int>(input.key)});
        sources.push_back(std::move(input.source));
    }
    return table;
}

void Blackboard::retain_parameters(std::uint64_t nodeId) {
    auto entry = parameters_.find(nodeId);
    if (entry != parameters_.end())
        ++entry->second.owners;
}

void Blackboard::release_parameters(std::uint64_t nodeId) {
    auto entry = parameters_.find(nodeId);
    if (entry == parameters_.end())
        return;
    if (entry->second.owners && --entry->second.owners)
        return;
    for (auto const& [type, key] : entry->second.sources) {
        auto& bucket = buckets_[std::to_underlying(type)];
        auto found = bucket.find(key);
        if (found == bucket.end() || !found->second.subscribers)
            continue;
        auto& subscribers = writable_subscribers_(found->second.subscribers);
        std::erase_if(subscribers.fields,
                      [nodeId](Input<LuaValue> const& input) { return input.nodeId == nodeId; });
        std::erase_if(subscribers.components,
                      [nodeId](Input<int> const& input) { return input.nodeId == nodeId; });
        if (subscribers.fields.empty() && subscribers.components.empty()) {
            if (std::holds_alternative<LuaNilType>(found->second.value))
                bucket.erase(found);
            else
                found->second.subscribers.reset();
        }
    }
    parameters_.erase(entry);
}

std::expected<void, StarException> Blackboard::set_output(ActionNode const& node,
                                                          LuaTable const& output) {
    for (auto const& [field, binding] : node.output) {
        if (std::to_underlying(binding.type) >= buckets_.size())
            return std::unexpected(invalid_parameter_type(binding.type));
        if (!binding.key)
            continue;
        auto value = output.get<LuaValue>(field);
        if (!value)
            return std::unexpected(std::move(value.error()));
        // set publishes the board value before notifying Lua, which can fail.
        if (binding.ephemeral)
            ephemeral_.emplace(binding.type, *binding.key);
        auto updated = set(binding.type, *binding.key, std::move(*value));
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }
    return {};
}

void Blackboard::begin_ephemerals() {
    if (pendingEphemeral_.empty())
        pendingEphemeral_.swap(ephemeral_);
    else {
        pendingEphemeral_.merge(ephemeral_);
        ephemeral_.clear();  // duplicates were already pending
    }
}

std::expected<void, StarException> Blackboard::clear_ephemerals() {
    while (!pendingEphemeral_.empty()) {
        auto old = pendingEphemeral_.extract(pendingEphemeral_.begin());
        if (ephemeral_.contains(old.value()))
            continue;
        auto cleared = set(old.value().first, old.value().second, LUA_NIL);
        if (!cleared) {
            pendingEphemeral_.insert(std::move(old));
            return std::unexpected(std::move(cleared.error()));
        }
    }
    return {};
}

namespace {

struct ActionOutput {
    std::optional<LuaTable> table;
};

}  // namespace

// A non-table second return is ignored, not a conversion failure. Validate the
// stack slot normally but only acquire a persistent registry handle for tables.
template <>
struct LuaConverter<ActionOutput> {
    [[nodiscard]] static std::expected<ActionOutput, StarException> to(LuaStackValue value) {
        auto table = LuaConverter<LuaTable>::to(value);
        if (!table)
            return std::unexpected(std::move(table.error()));
        return ActionOutput{std::move(*table)};
    }
};

namespace {

using ActionReturn = LuaTupleReturn<NodeStatus, ActionOutput>;

template <typename Result, typename... Args>
auto resume_node(LuaThread const& thread, Args const&... args) {
    performance::Span span(performance::Metric::BehaviorResume);
    return thread.resume<Result>(args...);
}

// Unlike the trace ring this covers the whole run. Register a private map once
// per producer and merge only after the engine has joined its worker threads.
auto const HOTSPOT_PATH = [] {
    auto path = std::getenv("ASTERBOUND_BEHAVIOR_HOTSPOTS");
    return path ? std::string(path) : std::string{};
}();

struct ActionHotspots {
    struct Cost {
        std::uint64_t calls{}, totalNs{}, maxNs{};
    };
    using Key = std::tuple<std::string, std::string, std::string, std::string>;
    using Costs = std::map<Key, Cost, std::less<>>;
    std::mutex registration;
    std::list<Costs> threads;

    Costs& attach() {
        std::lock_guard lock(registration);
        return threads.emplace_back();
    }

    ~ActionHotspots() {
        Costs totals;
        for (auto const& thread : threads) {
            for (auto const& [name, cost] : thread) {
                auto& sum = totals[name];
                sum.calls += cost.calls;
                sum.totalNs += cost.totalNs;
                sum.maxNs = std::max(sum.maxNs, cost.maxNs);
            }
        }
        std::ofstream out(HOTSPOT_PATH, std::ios::binary);
        out.imbue(std::locale::classic());
        out << "action,calls,total_ns,max_ns,tree,script,func\n";
        for (auto const& [key, cost] : totals) {
            auto const& [name, tree, script, func] = key;
            out << std::quoted(name, '"', '"') << ',' << cost.calls << ',' << cost.totalNs << ','
                << cost.maxNs << ',' << std::quoted(tree, '"', '"') << ','
                << std::quoted(script, '"', '"') << ',' << std::quoted(func, '"', '"') << '\n';
        }
        if (!out.flush())
            std::cerr << "Failed to write ASTERBOUND_BEHAVIOR_HOTSPOTS: " << HOTSPOT_PATH << '\n';
    }
};

// Vanilla /scripts/behavior.lua dispatches _ENV[args.func] after require(args.script).
// Inspect only actual string fields; a Mod __index must run only when Lua calls it.
std::string target_field(LuaTable const& parameters, std::string_view field) {
    auto value = parameters.raw_get<LuaValue>(field);
    if (value) {
        if (auto text = std::get_if<LuaString>(&*value))
            return text->to_string().utf8();
    }
    return {};
}

void record_action(String const& name, String const& tree, performance::Clock::time_point start,
                   std::string_view script = {}, std::string_view func = {}) {
    auto elapsed = std::chrono::duration_cast<performance::Ns>(performance::Clock::now() - start);
    static ActionHotspots report;
    thread_local auto& costs = report.attach();
    auto key = std::tie(name.utf8(), tree.utf8(), script, func);
    auto found = costs.find(key);
    if (found == costs.end())
        found = costs.try_emplace(ActionHotspots::Key(key)).first;
    auto& cost = found->second;
    auto ns = static_cast<std::uint64_t>(elapsed.count());
    ++cost.calls;
    cost.totalNs += ns;
    cost.maxNs = std::max(cost.maxNs, ns);
}

template <typename Node>
concept executable_node = std::same_as<Node, ActionNode> || std::same_as<Node, DecoratorNode> ||
                          std::same_as<Node, CompositeNode> || std::same_as<Node, SequenceNode> ||
                          std::same_as<Node, SelectorNode> || std::same_as<Node, ParallelNode> ||
                          std::same_as<Node, DynamicNode> || std::same_as<Node, RandomizeNode>;

StarException node_error(StarException error, std::string_view operation, String const& node,
                         String const& tree) {
    if (!error.is<LuaException>())
        return error;
    return StarException(Star::format("Lua Exception caught {} node {} in behavior {}", operation,
                                      node, tree),
                         ExceptionDiagnostic(error));
}

}  // namespace

BehaviorState::BehaviorState(ConstructionKey, std::shared_ptr<BehaviorTree const> tree,
                             LuaTable context, std::optional<std::weak_ptr<Blackboard>> board)
    : tree_(std::move(tree)),
      luaContext_(std::move(context)) {
    if (board) {
        board_ = std::move(*board);
    } else {
        ownedBoard_ = std::make_shared<Blackboard>(luaContext_);
        board_ = ownedBoard_;
    }
}

BehaviorState::~BehaviorState() {
    if (auto board = board_.lock()) {
        for (auto id : bindings_.key_view())
            board->release_parameters(id);
    }
}

std::expected<std::shared_ptr<BehaviorState>, StarException>
BehaviorState::create(std::shared_ptr<BehaviorTree const> tree, LuaTable context,
                      std::optional<std::weak_ptr<Blackboard>> board) {
    if (!tree || !tree->root)
        return std::unexpected(BehaviorException("Behavior tree has no root"));
    auto require = context.get<LuaFunction>("require");
    if (!require)
        return std::unexpected(std::move(require.error()));
    for (auto const& script : tree->scripts) {
        auto loaded = require->invoke(script);
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
    }
    auto state = std::make_shared<BehaviorState>(ConstructionKey{}, std::move(tree),
                                                 std::move(context), std::move(board));
    // Resolve by Lua function identity, never the node's name or the tree.
    // A later require can replace a vanilla global with a yielding Mod function.
    auto modes = state->luaContext_.raw_get<LuaValue>("__asterboundBehavior");
    if (!modes)
        return std::unexpected(std::move(modes.error()));
    state->functions_.reserve(state->tree_->functions.size());
    for (auto const& name : state->tree_->functions) {
        auto function = state->luaContext_.get<LuaFunction>(name);
        if (!function)
            return std::unexpected(std::move(function.error()));
        Function entry{std::move(*function)};
        if (auto table = std::get_if<LuaTable>(&*modes)) {
            auto mode = table->raw_get<LuaValue>(entry.script);
            if (!mode)
                return std::unexpected(std::move(mode.error()));
            if (auto predicate = std::get_if<LuaFunction>(&*mode))
                entry.execution = std::move(*predicate);
            else if (auto policy = std::get_if<LuaString>(&*mode)) {
                if (*policy == "invert")
                    entry.execution = Policy::Invert;
                else if (*policy == "fail")
                    entry.execution = Policy::Fail;
                else if (*policy == "succeed")
                    entry.execution = Policy::Succeed;
                else if (*policy == "optional")
                    entry.execution = Policy::Optional;
            }
        }
        state->functions_.set(name, std::move(entry));
    }
    return state;
}

auto BehaviorState::run(float dt) -> NodeResult {
    if (running_)
        return std::unexpected(BehaviorException("Cannot run the same behavior recursively"));
    running_ = true;
    auto finish = make_scope_exit([this] {
        running_ = false;
        if (std::exchange(clearRequested_, false))
            rootState_.clear();
    });
    lastDt_ = dt;
    if (ownedBoard_)
        ownedBoard_->begin_ephemerals();
    auto status = run_node_(*tree_->root, rootState_);
    if (status && ownedBoard_) {
        auto cleared = ownedBoard_->clear_ephemerals();
        if (!cleared)
            return std::unexpected(std::move(cleared.error()));
    }
    return status;
}

void BehaviorState::clear() {
    // A Lua callback can clear its own behavior while execute() borrows a child state.
    if (running_)
        clearRequested_ = true;
    else
        rootState_.clear();
}

std::weak_ptr<Blackboard> BehaviorState::blackboard() const {
    return board_;
}

std::expected<std::reference_wrapper<BehaviorState::Binding const>, StarException>
BehaviorState::resolve_parameters_(Blackboard& board, String const& name,
                                   StringMap<NodeParameter> const& inputs, std::uint64_t nodeId,
                                   std::optional<Binding>& transient) {
    performance::Span span(performance::Metric::BehaviorParameters);
    // The functions are frozen at create(), and run() excludes same-state
    // reentry. Other behaviors may grow the board's flat map during any Lua call.
    if (ownedBoard_) {
        auto found = bindings_.find(nodeId);
        if (found != bindings_.end())
            if (auto cached = std::get_if<Binding>(&found->second))
                return std::cref(*cached);
    }
    auto table = board.parameters(inputs, nodeId);
    if (!table)
        return std::unexpected(std::move(table.error()));
    auto [entry, inserted] = bindings_.try_emplace(nodeId);
    if (inserted)
        board.retain_parameters(nodeId);
    // Builder actions such as selectorActions repeatedly run a nested tree.
    // Resolve the name once per state, not once per visit or once per board.
    auto& cached = entry->second;
    if (auto function = std::get_if<FunctionRef>(&cached))
        return std::cref(transient.emplace(Binding{std::move(*table), *function}));
    auto function = functions_.get(name);
    if (!function)
        return std::unexpected(std::move(function.error()));
    Binding binding{std::move(*table), std::cref(function->get())};
    if (ownedBoard_)
        return std::cref(cached.emplace<Binding>(std::move(binding)));
    cached = binding.function;
    return std::cref(transient.emplace(std::move(binding)));
}

std::expected<LuaThread, StarException> BehaviorState::node_thread_(LuaFunction const& function) {
    performance::Span span(performance::Metric::BehaviorThread);
    // Even a dead coroutine can have escaped through coroutine.running().
    // Reusing it would let a script resume or close an unrelated node.
    auto thread = luaContext_.engine().create_thread();
    if (!thread)
        return std::unexpected(std::move(thread.error()));
    auto pushed = thread->push_function(function);
    if (!pushed)
        return std::unexpected(std::move(pushed.error()));
    return thread;
}

auto BehaviorState::run_node_(BehaviorNode const& node, NodeState& state) -> NodeResult {
    performance::counter(performance::Metric::BehaviorNodes, 1);
    auto status =
        std::visit([&](executable_node auto const& value) { return execute_(value, state); }, node);
    if (status && *status != NodeStatus::Running)
        state.clear();
    return status;
}

auto BehaviorState::run_child_(BehaviorNode const& node, std::unique_ptr<NodeState>& child)
    -> NodeResult {
    if (child)
        return run_node_(node, *child);
    // Synchronous children need only stack storage. Preserve a continuation on suspension or partial failure.
    NodeState local;
    auto status = run_node_(node, local);
    if (!local.empty())
        child = std::make_unique<NodeState>(std::move(local));
    return status;
}

auto BehaviorState::run_branch_(List<std::shared_ptr<BehaviorNode const>> const& children,
                                BranchState& branch, std::size_t index) -> NodeResult {
    if (branch.children)
        return run_node_(*children[index], branch.children[index]);
    // A synchronous early exit need not allocate or initialize every sibling.
    // A failed subtree may already own a continuation, just like a yielded one.
    NodeState local;
    auto status = run_node_(*children[index], local);
    if (!local.empty()) {
        branch.children = std::make_unique<NodeState[]>(children.size());
        branch.children[index] = std::move(local);
    }
    return status;
}

auto BehaviorState::execute_(ActionNode const& node, NodeState& state) -> NodeResult {
    auto start =
        HOTSPOT_PATH.empty() ? performance::Clock::time_point{} : performance::Clock::now();
    std::optional<ActionTarget> target;
    auto report = make_scope_exit([&] {
        if (HOTSPOT_PATH.empty())
            return;
        if (auto action = std::get_if<ActionState>(&state.value); action && action->target)
            record_action(node.name, tree_->name, start, action->target->script,
                          action->target->func);
        else if (target)
            record_action(node.name, tree_->name, start, target->script, target->func);
        else
            record_action(node.name, tree_->name, start);
    });
    performance::Span span(performance::Metric::BehaviorAction);
    auto borrowed = ownedBoard_ ? std::shared_ptr<Blackboard>{} : board_.lock();
    auto const& board = ownedBoard_ ? ownedBoard_ : borrowed;
    if (!board)
        return std::unexpected(BehaviorException("Behavior blackboard has expired"));
    bool starting = state.empty();
    auto finish = [&](std::optional<ActionReturn> const& result, LuaThread& thread) -> NodeResult {
        auto status = result ? std::get<0>(*result) : NodeStatus::Invalid;
        if (starting && status == NodeStatus::Running) {
            auto label = target ? std::make_unique<ActionTarget>(std::move(*target)) : nullptr;
            state.value.emplace<ActionState>(ActionState{std::move(thread), std::move(label)});
        }
        if (result && std::get<1>(*result).table) {
            auto output = board->set_output(node, *std::get<1>(*result).table);
            if (!output)
                return std::unexpected(std::move(output.error()));
        }
        return status;
    };
    if (starting) {
        std::optional<Binding> transient;
        auto binding =
            resolve_parameters_(*board, node.name, node.parameters, node.nodeId, transient);
        if (!binding)
            return std::unexpected(std::move(binding.error()));
        if (!HOTSPOT_PATH.empty() && node.name == "runFunction") {
            auto sample = performance::Clock::now();
            auto const& inputs = binding->get().parameters;
            target.emplace(
                ActionTarget{target_field(inputs, "script"), target_field(inputs, "func")});
            start += performance::Clock::now() - sample;
        }
        auto const& function = binding->get().function.get();
        if (auto predicate = std::get_if<LuaFunction>(&function.execution)) {
            // The guard returns nil before doing any work if a dependency changed.
            // Only these boolean leaves can omit the thread and blackboard userdata.
            auto result = predicate->invoke<NodeStatus>(binding->get().parameters);
            if (!result)
                return std::unexpected(node_error(std::move(result.error()), "running action",
                                                  node.name, tree_->name));
            if (*result == NodeStatus::Success || *result == NodeStatus::Failure)
                return *result;
        }
        auto thread = node_thread_(function.script);
        if (!thread)
            return std::unexpected(std::move(thread.error()));
        auto resumed = resume_node<ActionReturn>(*thread, binding->get().parameters, board_,
                                                 node.nodeId, lastDt_);
        if (!resumed)
            return std::unexpected(
                node_error(std::move(resumed.error()), "running action", node.name, tree_->name));
        return finish(*resumed, *thread);
    }
    auto& thread = std::get<ActionState>(state.value).thread;
    auto resumed = resume_node<ActionReturn>(thread, lastDt_);
    if (!resumed)
        return std::unexpected(
            node_error(std::move(resumed.error()), "resuming action", node.name, tree_->name));
    return finish(*resumed, thread);
}

auto BehaviorState::execute_(DecoratorNode const& node, NodeState& state) -> NodeResult {
    performance::Span span(performance::Metric::BehaviorDecorator);
    if (state.empty()) {
        auto borrowed = ownedBoard_ ? std::shared_ptr<Blackboard>{} : board_.lock();
        auto const& board = ownedBoard_ ? ownedBoard_ : borrowed;
        if (!board)
            return std::unexpected(BehaviorException("Behavior blackboard has expired"));
        std::optional<Binding> transient;
        auto binding =
            resolve_parameters_(*board, node.name, node.parameters, node.nodeId, transient);
        if (!binding)
            return std::unexpected(std::move(binding.error()));
        auto const& function = binding->get().function.get();
        if (auto policy = std::get_if<Policy>(&function.execution);
            policy && *policy != Policy::Script) {
            // Sample the gate once. Its child may suspend across changes to shouldRun.
            if (*policy == Policy::Optional) {
                auto enabled = binding->get().parameters.get<bool>("shouldRun");
                if (!enabled)
                    return std::unexpected(node_error(std::move(enabled.error()),
                                                      "initializing decorator", node.name,
                                                      tree_->name));
                if (!*enabled)
                    return NodeStatus::Failure;
            }
            state.value.emplace<SimpleDecorator>(*policy, nullptr);
        } else {
            auto thread = node_thread_(function.script);
            if (!thread)
                return std::unexpected(std::move(thread.error()));
            auto resumed =
                resume_node<NodeStatus>(*thread, binding->get().parameters, board_, node.nodeId);
            if (!resumed)
                return std::unexpected(node_error(std::move(resumed.error()),
                                                  "initializing decorator", node.name,
                                                  tree_->name));
            auto status = resumed->value_or(NodeStatus::Invalid);
            if (status != NodeStatus::Running)
                return status;
            state.value.emplace<DecoratorState>(DecoratorState{std::move(*thread), {}});
        }
    }
    if (auto simple = std::get_if<SimpleDecorator>(&state.value)) {
        auto child = run_child_(*node.child, simple->child);
        if (!child)
            return std::unexpected(std::move(child.error()));
        if (*child != NodeStatus::Success && *child != NodeStatus::Failure)
            return NodeStatus::Running;
        if (simple->policy == Policy::Invert)
            return *child == NodeStatus::Success ? NodeStatus::Failure : NodeStatus::Success;
        if (simple->policy == Policy::Optional)
            return *child;
        return simple->policy == Policy::Succeed ? NodeStatus::Success : NodeStatus::Failure;
    }
    auto& decorator = std::get<DecoratorState>(state.value);
    for (;;) {
        auto child = run_child_(*node.child, decorator.child);
        if (!child)
            return std::unexpected(std::move(child.error()));
        if (*child != NodeStatus::Success && *child != NodeStatus::Failure)
            return NodeStatus::Running;
        auto resumed = resume_node<NodeStatus>(decorator.thread, *child);
        if (!resumed)
            return std::unexpected(node_error(std::move(resumed.error()), "resuming decorator",
                                              node.name, tree_->name));
        auto status = resumed->value_or(NodeStatus::Invalid);
        if (status != NodeStatus::Running)
            return status;
    }
}

auto BehaviorState::execute_(CompositeNode const& node, NodeState& state) -> NodeResult {
    return std::visit([&](executable_node auto const& value) { return execute_(value, state); },
                      node);
}

auto BehaviorState::execute_(SequenceNode const& node, NodeState& state) -> NodeResult {
    return run_serial_(node.children, state, NodeStatus::Failure, NodeStatus::Success);
}

auto BehaviorState::execute_(SelectorNode const& node, NodeState& state) -> NodeResult {
    return run_serial_(node.children, state, NodeStatus::Success, NodeStatus::Failure);
}

auto BehaviorState::run_serial_(List<std::shared_ptr<BehaviorNode const>> const& children,
                                NodeState& state, NodeStatus stop, NodeStatus exhausted)
    -> NodeResult {
    if (state.empty())
        state.value.emplace<CursorState>(CursorState{});
    auto& cursor = std::get<CursorState>(state.value);
    while (cursor.index < children.size()) {
        auto status = run_child_(*children[cursor.index], cursor.child);
        if (!status || *status == stop || *status == NodeStatus::Running)
            return status;
        ++cursor.index;
    }
    return exhausted;
}

auto BehaviorState::execute_(ParallelNode const& node, NodeState& state) -> NodeResult {
    if (node.children.empty())
        return NodeStatus::Running;
    if (state.empty())
        state.value.emplace<BranchState>(BranchState{});
    auto& branch = std::get<BranchState>(state.value);
    int failed = 0, succeeded = 0;
    for (std::size_t i = 0; i < node.children.size(); ++i) {
        auto status = run_branch_(node.children, branch, i);
        if (!status)
            return std::unexpected(std::move(status.error()));
        if (*status == NodeStatus::Success)
            ++succeeded;
        else if (*status == NodeStatus::Failure)
            ++failed;
        if (succeeded >= node.succeed)
            return NodeStatus::Success;
        if (failed >= node.fail)
            return NodeStatus::Failure;
    }
    return NodeStatus::Running;
}

auto BehaviorState::execute_(DynamicNode const& node, NodeState& state) -> NodeResult {
    if (node.children.empty())
        return std::unexpected(BehaviorException("Dynamic behavior node has no children"));
    if (state.empty())
        state.value.emplace<BranchState>(BranchState{});
    auto& branch = std::get<BranchState>(state.value);
    for (std::size_t i = 0; i <= branch.index; ++i) {
        auto status = run_branch_(node.children, branch, i);
        if (!status)
            return std::unexpected(std::move(status.error()));
        if (i == branch.index && *status == NodeStatus::Failure) {
            if (++branch.index == node.children.size())
                return NodeStatus::Failure;
        } else if (i < branch.index &&
                   (*status == NodeStatus::Success || *status == NodeStatus::Running)) {
            if (branch.children)
                branch.children[branch.index].clear();
            branch.index = i;
        }
        if (*status == NodeStatus::Success)
            return NodeStatus::Success;
    }
    return NodeStatus::Running;
}

auto BehaviorState::execute_(RandomizeNode const& node, NodeState& state) -> NodeResult {
    if (state.empty()) {
        if (node.children.empty())
            return std::unexpected(BehaviorException("Randomize behavior node has no children"));
        auto root = lua_execution_root(luaContext_.engine());
        if (!root)
            return std::unexpected(std::move(root.error()));
        auto index = root->get().random().uniform_uint(node.children.size() - 1);
        state.value.emplace<CursorState>(CursorState{static_cast<std::size_t>(index), {}});
    }
    auto& cursor = std::get<CursorState>(state.value);
    return run_child_(*node.children[cursor.index], cursor.child);
}
}  // namespace Star
