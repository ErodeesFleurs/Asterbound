module;
import std;
import star.algorithm;
import star.entity;
import star.format;
import star.game_types;
import star.motion_storage;
import star.performance;
import star.simulation_boundary;
import star.simulation_batches;
import star.type_identity;
import star.unique_function;
import star.vector;

namespace Star {

class EntityMap;
class EntityCommands;
class Projectile;
class ItemDrop;

// Components move on growth and swap removal. Never persist a component address
// across a structural change; the stable identity is the full registration.
template <typename T>
concept entity_component =
    std::movable<T> && std::same_as<T, std::remove_cvref_t<T>> && (!std::same_as<T, bool>);

// Owner-thread version shared by any number of independent readers. Keep a
// cursor with its derived data, in the same registration as the producer for
// per-entity components. Resolve the full handle again after a callback.
class EntityChanges {
    std::uint64_t version_ = 1;
public:
    class Cursor {
        friend class EntityChanges;
        std::uint64_t seen_ = 0;
    public:
        void invalidate() noexcept {
            seen_ = 0;
        }
    };

    void mark() noexcept {
        ++version_;
    }
    std::uint64_t version() const noexcept {
        return version_;
    }
    bool pending(Cursor const& cursor) const noexcept {
        return cursor.seen_ != version_;
    }
    [[nodiscard]] bool acknowledge(Cursor& cursor, std::uint64_t observed) const noexcept {
        if (observed != version_)
            return false;
        cursor.seen_ = observed;
        return true;
    }
};

class EntityRegistry {
    friend class EntityMap;
    friend class EntityCommands;
    static constexpr auto NONE = std::numeric_limits<std::uint32_t>::max();
    struct Slot {
        EntityHandle handle;
        std::shared_ptr<Entity> owner;
        std::uint32_t next = NONE;
        std::uint16_t capabilities = 0;
        EntityType type{};
        // The registration borrow pins the concrete owner through retirement.
        // Never cache a reference into a movable component pool here.
        std::variant<std::monostate, std::reference_wrapper<Projectile>,
                     std::reference_wrapper<ItemDrop>> native{};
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
        bool projectsVelocity = false;

        template <typename... Args>
        T& append(EntityHandle handle, Args&&... args) {
            if (handle.slot >= sparse.size())
                sparse.resize(std::size_t(handle.slot) + 1, NONE);
            values.emplace_back(std::forward<Args>(args)...);
            sparse[handle.slot] = static_cast<std::uint32_t>(handles.size());
            handles.push_back(handle);
            return values.back();
        }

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
    std::size_t liveCount_ = 0;
    std::vector<std::unique_ptr<Storage>> pools_;
    MotionStorage motion_;
    std::vector<float> projectedSpeeds_;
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
        if (performance::ENABLED)
            ++performance::gEntityWork.lookups;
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

    // For a fixed registration snapshot. Pool objects are stable, their rows
    // are not. A pool absent at entry contributes no members to this pass.
    template <entity_component T>
    auto snapshot_lookup() const& {
        return [this, pool = pool_<T>()](EntityHandle handle)
                   -> std::optional<std::reference_wrapper<T const>> {
            if (performance::ENABLED)
                ++performance::gEntityWork.lookups;
            if (pool) {
                auto const& storage = pool->get();
                auto i = storage.index(handle);
                if (i != NONE && contains(handle))
                    return std::cref(storage.values[i]);
            }
            return {};
        };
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
        return std::ref(attach_(pool, handle, std::forward<Args>(args)...));
    }

    template <entity_component T>
    [[nodiscard]] std::expected<void, StarException> erase(EntityHandle handle) {
        if (denseDepth_)
            return std::unexpected(StarException("Cannot erase components during dense traversal"));
        if (auto pool = pool_<T>(); pool && contains(handle))
            pool->get().erase_slot(handle.slot);
        return {};
    }
private:
    template <entity_component T, typename... Args>
    T& attach_(Pool<T>& pool, EntityHandle handle, Args&&... args) {
        // A replacement display needs an initial sample even if velocity has
        // already been acknowledged. Do not manufacture a physics revision.
        if (pool.projectsVelocity)
            if (auto i = motion_.index(handle))
                motion_.activity_[*i / 64].velocity |= MotionStorage::bit_(*i);
        return pool.append(handle, std::forward<Args>(args)...);
    }
public:
    // One default component per live registration. Only births or explicit
    // erasure require reconciliation; retirements already compact every pool.
    // The callback is owner-only and must not depend on entity update order.
    template <entity_component T, typename Visit>
    requires std::default_initializable<T>
    [[nodiscard]] std::expected<void, StarException> each_registered(Visit&& visit) & {
        if (denseDepth_)
            return std::unexpected(StarException("Cannot populate during dense traversal"));
        auto& pool = assure_<T>();
        if (pool.handles.size() != liveCount_ || retired_ != NONE) {
            if (liveCount_ > pool.handles.capacity()) {
                auto capacity = std::max(liveCount_, 2 * pool.handles.capacity());
                pool.handles.reserve(capacity);
                pool.values.reserve(capacity);
            }
            if (pool.sparse.size() < slots_.size())
                pool.sparse.resize(slots_.size(), NONE);
            for (auto const& slot : slots_)
                if (slot.handle.generation && pool.sparse[slot.handle.slot] == NONE)
                    attach_(pool, slot.handle);
        }
        each_attached<T>([&](EntityHandle handle, Entity& entity, T& value) {
            if constexpr (std::invocable<Visit&, Entity&, T&>)
                std::invoke(visit, entity, value);
            else
                std::invoke(visit, handle, entity, value);
        });
        return {};
    }

    // Sample only existing sinks. A birth during the tick still needs its
    // initial velocity after each_registered attaches the missing component.
    template <entity_component T, typename Visit>
    void each_attached(Visit&& visit) & {
        each<T>([&](EntityHandle handle, T& value) {
            std::invoke(visit, handle, *slots_[handle.slot].owner, value);
        });
    }
private:
    static constexpr std::size_t SPEED_GRAIN = 64;
    static void project_speeds_(MotionStorage const& motion, std::size_t first, std::size_t end,
                                auto&& emit) {
        for (auto word = first; word < end; ++word) {
            auto pending = motion.activity_[word].velocity;
            if (!pending)
                continue;
            auto base = word * 64;
            auto const& tile = motion.tile_(base);
            auto const& vx = tile.scalars[std::to_underlying(MotionScalar::Vx)];
            auto const& vy = tile.scalars[std::to_underlying(MotionScalar::Vy)];
            if (pending == ~std::uint64_t{}) {
                using Four = float __attribute__((vector_size(16)));
                for (std::size_t lane = 0; lane < 64; lane += 4) {
                    Four x, y;
                    std::memcpy(&x, std::addressof(vx[lane]), sizeof(x));
                    std::memcpy(&y, std::addressof(vy[lane]), sizeof(y));
                    auto speeds = __builtin_elementwise_sqrt(x * x + y * y);
                    for (unsigned j = 0; j < 4; ++j)
                        emit(base + lane + j, speeds[j]);
                }
            } else {
                for (auto bits = pending; bits; bits &= bits - 1) {
                    auto lane = std::countr_zero(bits);
                    emit(base + lane, Vec2F(vx[lane], vy[lane]).magnitude());
                }
            }
        }
    }
public:
    bool dense_speeds(SimulationBatches batches) const {
        if (denseDepth_ || !batches.parallel(motion_.activity_.size(), SPEED_GRAIN))
            return false;
        std::size_t dirty = 0;
        for (auto const& word : motion_.activity_) {
            dirty += std::popcount(word.velocity);
            if (dirty >= 2 * SPEED_GRAIN * 64)
                return true;
        }
        return false;
    }

    // One sink consumes the velocity mask. The join may only run pure work:
    // motion rows, revisions and activity words are frozen until it returns.
    template <entity_component T, float T::* speed, typename Join = std::nullptr_t>
    [[nodiscard]] std::expected<void, StarException> project_speeds(Join join = nullptr) & {
        auto found = pool_<T>();
        if (!found)
            return {};
        auto& pool = found->get();
        pool.projectsVelocity = true;
        auto publish = [&](std::size_t row, float fSpeed) {
            auto index = pool.index(motion_.handles_[row]);
            if (index == NONE)
                return;
            pool.values[index].*speed = fSpeed;
            motion_.revisions_[row].mask &= ~std::to_underlying(MotionChange::Velocity);
            motion_.activity_[row / 64].velocity &= ~MotionStorage::bit_(row);
        };
        auto words = motion_.activity_.size();
        if constexpr (std::same_as<Join, std::nullptr_t>) {
            project_speeds_(motion_, 0, words, publish);
        } else {
            projectedSpeeds_.resize(motion_.handles_.size());
            auto project = [&motion = std::as_const(motion_),
                            output = std::span(projectedSpeeds_)](std::size_t first,
                                                                  std::size_t end, std::size_t)
                -> std::expected<void, StarException> {
                project_speeds_(motion, first, end,
                                [&](std::size_t row, float fSpeed) { output[row] = fSpeed; });
                return {};
            };
            if (auto result = join(words, project); !result)
                return result;
            for (std::size_t word = 0; word < words; ++word) {
                for (auto bits = motion_.activity_[word].velocity; bits; bits &= bits - 1) {
                    auto row = word * 64 + std::countr_zero(bits);
                    publish(row, projectedSpeeds_[row]);
                }
            }
        }
        return {};
    }

    template <entity_component T, float T::* speed>
    void refresh_speeds(SimulationBatches batches = {}) & {
        if (dense_speeds(batches) &&
            project_speeds<T, speed>([&](std::size_t words, auto& project) {
                return batches.run(words, SPEED_GRAIN, project);
            }))
            return;
        (void)project_speeds<T, speed>();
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
using ::Star::EntityChanges;
using ::Star::EntityRegistry;
using ::Star::EntityCommands;
using ::Star::entity_component;
}  // namespace Star
