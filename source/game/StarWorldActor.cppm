module;
import std;
import star.format;
import star.game_types;
import star.json;
import star.list;
import star.rpc_promise;
import star.simulation_runtime;
import star.string;
import star.thread;
import star.world;
import star.world_services;

namespace Star {

// A request is owned by exactly one target mailbox until detached for delivery.
template <typename Target>
struct WorldRequest {
    String message;
    JsonArray args;
    RpcPromiseKeeper<Json> promise;
};

class WorldClient;
class WorldServer;

// Synchronous turns may run on the caller (including before launch and after
// join). Only the current writer may reenter. Posting never needs a turn, so
// a producer cannot block behind Lua or a storage operation.

template <typename Target>
class WorldActor final {
    static constexpr bool CLIENT = std::same_as<Target, WorldClient>;
    static_assert(CLIENT || std::same_as<Target, WorldServer>);
    static String rejection_() {
        if constexpr (CLIENT)
            return "Subworld retired";
        else
            return "World server stopped";
    }
public:
    using Request = WorldRequest<Target>;
    enum class State { Stopped, Accepting, Closed };

    explicit WorldActor(std::shared_ptr<Target> target)
    requires(!CLIENT)
        : target_(std::move(target)),
          state_(State::Stopped) {}
    WorldActor(std::shared_ptr<Target> target, std::shared_ptr<std::atomic<bool> const> pause)
    requires CLIENT
        : target_(std::move(target)),
          runtime_(std::move(pause)),
          state_(State::Accepting) {}

    class Turn final {
        friend class WorldActor;
        explicit Turn(WorldActor const& actor)
            : actor_(actor),
              lock_(actor.writer_, std::defer_lock) {
            lock_with_diagnostics(lock_);
        }
        WorldActor const& actor_;
        std::unique_lock<std::recursive_mutex> lock_;
    public:
        Turn(Turn const&) = delete;
        Turn& operator=(Turn const&) = delete;
        Target& world() const& noexcept {
            return *actor_.target_;
        }
        Target& world() const&& = delete;

        // Detach at the original post-update fence, not at tick entry. A
        // callback posting another request cannot extend the current batch.
        template <typename Receive>
        [[nodiscard]] std::expected<void, StarException> dispatch(Receive&& receive) {
            auto requests = actor_.take_();
            return settle_world_message_batch(requests, std::forward<Receive>(receive));
        }
    };

    [[nodiscard]] Turn enter() const& {
        return Turn(*this);
    }
    Turn enter() const&& = delete;
    WorldServices const& services() const noexcept {
        return target_->services();
    }
    SimulationRuntime& runtime() noexcept {
        return runtime_;
    }
    SimulationRuntime const& runtime() const noexcept {
        return runtime_;
    }

    [[nodiscard]] std::expected<void, StarException> start(Thread& thread) {
        std::lock_guard lock(runtime_.control());
        if constexpr (CLIENT) {
            if (runtime_.stop_requested())
                return std::unexpected(StarException("Cannot restart a retired client world"));
        } else if (state_ == State::Closed) {
            return std::unexpected(StarException("Cannot start a closed world server"));
        }
        if (!thread.is_joined())
            return {};
        auto started = runtime_.launch(thread, services().content);
        if (!started)
            return std::unexpected(std::move(started.error()));
        if (*started)
            state_ = State::Accepting;
        return {};
    }

    [[nodiscard]] std::expected<void, StarException> post(List<Request> requests)
    requires(!CLIENT)
    {
        {
            std::lock_guard lock(runtime_.control());
            if (state_ == State::Accepting) {
                if (pending_.empty())
                    pending_ = std::move(requests);
                else
                    pending_.append_range(std::move(requests));
                return {};
            }
        }
        return reject_(requests);
    }
    [[nodiscard]] std::expected<void, StarException> post(Request&& request)
    requires CLIENT
    {
        {
            std::lock_guard lock(runtime_.control());
            if (state_ == State::Accepting && !runtime_.stop_requested()) {
                pending_.push_back(std::move(request));
                return {};
            }
        }
        return request.promise.fail(rejection_());
    }

    [[nodiscard]] std::expected<void, StarException> retire(bool permanent) {
        List<Request> pending;
        {
            std::lock_guard lock(runtime_.control());
            if (state_ != State::Closed)
                state_ = permanent ? State::Closed : State::Stopped;
            pending = std::exchange(pending_, {});
        }
        return reject_(pending);
    }
private:
    List<Request> take_() const {
        std::lock_guard lock(runtime_.control());
        return std::exchange(pending_, {});
    }
    static std::expected<void, StarException> reject_(List<Request>& batch) {
        std::optional<StarException> error;
        for (auto& request : batch) {
            auto failed = request.promise.fail(rejection_());
            if (!failed && !error)
                error = std::move(failed.error());
        }
        if (error)
            return std::unexpected(std::move(*error));
        return {};
    }
    std::shared_ptr<Target> target_;
    mutable std::recursive_mutex writer_;
    SimulationRuntime runtime_;
    State state_;
    mutable List<Request> pending_;
};
}  // namespace Star

export module star.world_actor;
export namespace Star {
using ::Star::WorldActor;
using ::Star::WorldRequest;
}  // namespace Star
