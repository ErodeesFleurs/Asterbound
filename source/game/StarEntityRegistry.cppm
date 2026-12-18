module;
import std;
import star.algorithm;
import star.entity;
import star.format;
import star.game_types;
import star.motion_storage;
import star.simulation_boundary;
import star.type_identity;
import star.unique_function;
import star.vector;

namespace Star {

class EntityMap;
class EntityCommands;

// Components move on growth and swap removal. Never persist a component address
// across a structural change; the stable identity is the full registration.
template <typename T>
concept entity_component =
    std::movable<T> && std::same_as<T, std::remove_cvref_t<T>> && (!std::same_as<T, bool>);

class EntityRegistry {
    friend class EntityMap;
    friend class EntityCommands;
    static constexpr auto NONE = std::numeric_limits<std::uint32_t>::max();
    struct Slot {
        EntityHandle handle;
        std::shared_ptr<Entity> owner;
        std::uint32_t next = NONE;
        std::uint8_t capabilities = 0;
    };

    struct Storage {
        explicit Storage(TypeKey key) : key(key) {}
        virtual ~Storage() = default;
        virtual void erase_slot(std::uint32_t slot) = 0;
        TypeKey key;
    };

    template <entity_component T>
    struct Pool final : Storage {
        Pool() : Storage(type_key<T>()) {}
        std::vector<std::uint32_t> sparse;
        std::vector<EntityHandle> handles;
        std::vector<T> values;

        std::uint32_t index(EntityHandle handle) const {
            if (handle.slot >= sparse.size())
                return NONE;
            auto i = sparse[handle.slot];
            return i != NONE && handles[i] == handle ? i : NONE;
        }

        void erase_slot(std::uint32_t slot) override {
            if (slot >= sparse.size() || sparse[slot] == NONE)
                return;
            auto i = std::exchange(sparse[slot], NONE);
            // Release the old value only after repairing both directions.
            [[maybe_unused]] auto removed = std::move(values[i]);
            if (i != handles.size() - 1) {
                handles[i] = handles.back();
                sparse[handles[i].slot] = i;
                values[i] = std::move(values.back());
            }
            handles.pop_back();
            values.pop_back();
        }
    };

    template <entity_component T, typename Self>
    auto pool_(this Self& self) {
        using P = std::conditional_t<std::is_const_v<Self>, Pool<T> const, Pool<T>>;
        using Result = std::optional<std::reference_wrapper<P>>;
        for (auto const& storage : self.pools_)
            if (storage->key == type_key<T>())
                return Result(std::in_place, static_cast<P&>(*storage));
        return Result{};
    }

    template <entity_component T>
    Pool<T>& assure_() {
        if (auto found = pool_<T>())
            return found->get();
        return static_cast<Pool<T>&>(*pools_.emplace_back(std::make_unique<Pool<T>>()));
    }

    EntityRegistry() = default;
    [[nodiscard]] std::expected<std::reference_wrapper<Slot>, StarException>
    insert_(EntityId id, std::shared_ptr<Entity> owner);
    std::shared_ptr<Entity> retire_(Slot& slot);
    void recycle_(std::uint32_t index) const;
    void end_borrow_() const;
    auto borrow_() const {
        ++borrowDepth_;
        return make_scope_exit([this] { end_borrow_(); });
    }

    // Slots stay stable through nested traversals. Reuse and component teardown
    // wait for the outermost borrow, while membership changes immediately.
    mutable std::deque<Slot> slots_;
    mutable std::uint32_t free_ = NONE;
    mutable std::uint32_t retired_ = NONE;
    mutable std::size_t borrowDepth_ = 0;
    std::size_t denseDepth_ = 0;
    std::vector<std::unique_ptr<Storage>> pools_;
    MotionStorage motion_;
public:
    EntityRegistry(EntityRegistry const&) = delete;
    EntityRegistry& operator=(EntityRegistry const&) = delete;

    MotionStorage& motion() & noexcept {
        return motion_;
    }
    MotionStorage const& motion() const& noexcept {
        return motion_;
    }
    bool acknowledge_motion(EntityHandle handle, std::uint64_t version, MotionChange consumed) {
        return motion_.acknowledge(handle, version, consumed);
    }

    [[nodiscard]] bool contains(EntityHandle handle) const noexcept {
        return handle.generation && handle.slot < slots_.size() &&
               slots_[handle.slot].handle == handle;
    }

    template <entity_component T, typename Self>
    [[nodiscard]] auto get(this Self& self, EntityHandle handle) {
        using Value = std::conditional_t<std::is_const_v<Self>, T const, T>;
        using Result = std::optional<std::reference_wrapper<Value>>;
        if (auto pool = self.template pool_<T>()) {
            auto& storage = pool->get();
            auto i = storage.index(handle);
            if (i != NONE && self.contains(handle))
                return Result(std::in_place, storage.values[i]);
        }
        return Result{};
    }

    template <entity_component T, typename... Args>
    [[nodiscard]] std::expected<std::reference_wrapper<T>, StarException>
    ensure(EntityHandle handle, Args&&... args) {
        if (!contains(handle))
            return std::unexpected(StarException("Cannot attach a component to a stale entity"));
        if (denseDepth_) {
            if (auto current = get<T>(handle))
                return *current;
            return std::unexpected(StarException("Cannot add components during dense traversal"));
        }
        auto& pool = assure_<T>();
        if (auto i = pool.index(handle); i != NONE)
            return std::ref(pool.values[i]);
        if (handle.slot >= pool.sparse.size())
            pool.sparse.resize(std::size_t(handle.slot) + 1, NONE);
        pool.values.emplace_back(std::forward<Args>(args)...);
        pool.sparse[handle.slot] = static_cast<std::uint32_t>(pool.handles.size());
        pool.handles.push_back(handle);
        return std::ref(pool.values.back());
    }

    template <entity_component T>
    [[nodiscard]] std::expected<void, StarException> erase(EntityHandle handle) {
        if (denseDepth_)
            return std::unexpected(StarException("Cannot erase components during dense traversal"));
        if (auto pool = pool_<T>(); pool && contains(handle))
            pool->get().erase_slot(handle.slot);
        return {};
    }

    // Join changed physical velocity with a writable component field. No
    // callbacks or structural edits between reading the columns and consuming
    // their bits. Rows without the destination stay pending until attachment.
    template <entity_component T, float T::* Speed>
    void refresh_speeds() & {
        auto found = pool_<T>();
        if (!found)
            return;
        auto& pool = found->get();
        motion_.each_chunk<MotionScalar::Vx, MotionScalar::Vy>(
            [&](std::size_t base, auto vx, auto vy) {
                auto& pending = motion_.activity_[base / 64].velocity;
                for (auto bits = pending; bits; bits &= bits - 1) {
                    auto lane = std::countr_zero(bits);
                    auto row = base + lane;
                    auto index = pool.index(motion_.handles_[row]);
                    if (index == NONE)
                        continue;
                    pool.values[index].*Speed = Vec2F(vx[lane], vy[lane]).magnitude();
                    motion_.revisions_[row].mask &= ~std::to_underlying(MotionChange::Velocity);
                    pending &= ~MotionStorage::bit_(row);
                }
            });
    }

    template <entity_component... T>
    struct Optional {};
    template <entity_component... T>
    struct Without {};

    // A query borrows its registry. Pools are heap-stable, but absent pools
    // may appear after playback. Never cache row indices across swap removal.
    template <entity_component Write, entity_component... Read, entity_component... Maybe,
              entity_component... Excluded>
    requires((!std::same_as<Write, Read> && ...) && (!std::same_as<Write, Maybe> && ...))
    auto query(Optional<Maybe...> = {}, Without<Excluded...> = {}) & {
        auto resolve = [this] {
            auto const& r = *this;
            return std::tuple{std::make_tuple(r.template pool_<Read>()...),
                              std::make_tuple(r.template pool_<Maybe>()...),
                              std::make_tuple(r.template pool_<Excluded>()...)};
        };
        return [this, resolve, count = pools_.size(), plan = resolve()](auto&& visit) mutable {
            if (count != pools_.size()) {
                plan = resolve();
                count = pools_.size();
            }
            using Result =
                std::invoke_result_t<decltype(visit)&, EntityHandle, Write&, Read const&...,
                                     std::optional<std::reference_wrapper<Maybe const>>...>;
            return each<Write>([&](EntityHandle handle, Write& dest) -> Result {
                auto lookup =
                    [&]<typename T>(std::optional<std::reference_wrapper<Pool<T> const>> p)
                    -> std::optional<std::reference_wrapper<T const>> {
                    if (p) {
                        auto i = p->get().index(handle);
                        if (i != NONE)
                            return std::cref(p->get().values[i]);
                    }
                    return {};
                };
                if (std::apply([&](auto... p) { return (lookup(p).has_value() || ...); },
                               std::get<2>(plan)))
                    return Result();
                return std::apply(
                    [&](auto... source) -> Result {
                        if (!(source && ...))
                            return Result();
                        return std::apply(
                            [&](auto... extra) -> Result {
                                return std::invoke(visit, handle, dest, source->get()...,
                                                   lookup(extra)...);
                            },
                            std::get<1>(plan));
                    },
                    std::apply([&](auto... p) { return std::make_tuple(lookup(p)...); },
                               std::get<0>(plan)));
            });
        };
    }

    // Dense order is not simulation order. Use for independent per-row work;
    // enqueue structural edits and apply them after the traversal succeeds.
    template <entity_component T, typename Visit>
    auto each(Visit&& visit) -> std::invoke_result_t<Visit&, EntityHandle, T&> {
        using Result = std::invoke_result_t<Visit&, EntityHandle, T&>;
        static_assert(std::is_void_v<Result> ||
                      std::same_as<Result, std::expected<void, StarException>>);
        auto found = pool_<T>();
        if (!found)
            return Result();
        auto borrow = borrow_();
        ++denseDepth_;
        auto release = make_scope_exit([&] { --denseDepth_; });
        auto& pool = found->get();
        for (std::size_t i = 0; i < pool.values.size(); ++i) {
            auto handle = pool.handles[i];
            if (retired_ != NONE && !contains(handle))
                continue;
            if constexpr (std::is_void_v<Result>)
                std::invoke(visit, handle, pool.values[i]);
            else if (auto result = std::invoke(visit, handle, pool.values[i]); !result)
                return result;
        }
        return Result();
    }
};

// A command buffer belongs to one world. Structural edits commit in submission
// order. On failure the successful prefix stays published; never replay it.
// The tick's existing homogeneous birth/death lists can drain without boxing.
class EntityCommands {
    using Result = std::expected<void, StarException>;
    using Command = UniqueFunction<Result(EntityRegistry&)>;
    EntityRegistry& registry_;
    std::vector<Command> pending_;
    bool applying_ = false;
public:
    explicit EntityCommands(EntityRegistry& registry) : registry_(registry) {}

    template <entity_component T>
    void attach(EntityHandle handle, T value) {
        pending_.emplace_back(
            [handle, value = std::move(value)](EntityRegistry& registry) mutable -> Result {
                if (registry.contains(handle)) {
                    auto entry = registry.ensure<T>(handle, std::move(value));
                    if (!entry)
                        return std::unexpected(std::move(entry.error()));
                }
                return {};
            });
    }

    template <entity_component T>
    void erase(EntityHandle handle) {
        pending_.emplace_back(
            [handle](EntityRegistry& registry) { return registry.erase<T>(handle); });
    }

    template <typename Add>
    void create(std::shared_ptr<Entity> entity, Add add) {
        pending_.emplace_back([entity = std::move(entity), add = std::move(add)](
                                  EntityRegistry&) mutable { return std::invoke(add, entity); });
    }

    template <typename Remove>
    void destroy(EntityHandle handle, Remove remove) {
        pending_.emplace_back(
            [handle, remove = std::move(remove)](EntityRegistry& registry) mutable -> Result {
                return registry.contains(handle) ? std::invoke(remove, handle.id) : Result{};
            });
    }

    [[nodiscard]] Result flush() {
        if (applying_ || registry_.denseDepth_)
            return std::unexpected(
                StarException("Cannot flush during traversal or command playback"));
        applying_ = true;
        auto release = make_scope_exit([&] { applying_ = false; });
        // Reentrant submissions belong to the next flush, including on failure.
        auto batch = std::exchange(pending_, {});
        for (auto& command : batch)
            if (auto result = command(registry_); !result)
                return result;
        batch.clear();
        if (pending_.empty())
            pending_.swap(batch);
        return {};
    }

    template <std::ranges::input_range Entities, typename Add>
    [[nodiscard]] static Result create_batch(Entities const& entities, Add&& add) {
        for (auto const& entity : entities)
            if (auto result = std::invoke(add, entity); !result)
                return result;
        return {};
    }

    template <typename Remove>
    [[nodiscard]] static Result destroy_batch(EntityRegistry const& registry,
                                              std::span<EntityHandle const> handles,
                                              Remove&& remove) {
        for (auto handle : handles)
            if (registry.contains(handle))
                if (auto result = std::invoke(remove, handle.id); !result)
                    return result;
        return {};
    }
};

}  // namespace Star

export module star.entity_registry;
export namespace Star {
using ::Star::EntityRegistry;
using ::Star::EntityCommands;
using ::Star::entity_component;
}  // namespace Star
