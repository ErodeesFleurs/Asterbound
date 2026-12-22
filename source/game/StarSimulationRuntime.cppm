module;
import std;
import star.algorithm;
import star.content_runtime;
import star.format;
import star.execution;
import star.game_types;
import star.simulation_graph;
import star.logging;
import star.owner_scheduler;
import star.string;
import star.tick_rate_monitor;
import star.world_services;

namespace Star {
class Thread;

// One native world worker. The host owns the packet queues and decides which
// messages to admit and how to settle them when the loop returns.
class SimulationRuntime final {
public:
    // Servers acquire a fresh stop state at launch. Headless clients admit
    // messages before launch, so retirement must already be observable then.
    SimulationRuntime() : stopSource_(std::nostopstate) {}
    explicit SimulationRuntime(std::shared_ptr<std::atomic<bool> const> pause)
        : pause_(std::move(pause)) {}

    // Admission, launch and cancellation share the same lock. Never hold it
    // through join, a tick, or owner-queue dispatch.
    std::recursive_mutex& control() const noexcept {
        return control_;
    }
    [[nodiscard]] std::expected<bool, StarException> launch(Thread& worker,
                                                            ContentRuntime& content);
    void request_stop(std::unique_lock<std::recursive_mutex> lock);
    bool stop_requested() const noexcept {
        return stopSource_.stop_requested();
    }
    void set_pause(std::shared_ptr<std::atomic<bool> const> pause) {
        pause_ = std::move(pause);
    }
    bool should_advance(SimulationClock tick) const {
        return tick.advances(pause_ && pause_->load());
    }
    std::optional<OwnerScheduler> scheduler() const;

    std::optional<ContentSnapshot> take_startup() {
        return std::exchange(startup_, {});
    }
    [[nodiscard]] static std::expected<TickRateApproacher, StarException> pacing(double step,
                                                                                 double window);

    // The first client batch includes WorldStart. Only that batch inherits the
    // admitting tick's generation; release it before sleeping or retiring.
    template <typename Update>
    [[nodiscard]] std::expected<void, StarException>
    run_client(WorldServices const& services, ClientSubWorldId id,
               std::optional<ContentSnapshot> startup, double window, Update&& update) {
        auto stop = stopSource_.get_token();
        auto timing = services.timing.client_snapshot();
        auto rate = pacing(timing.timeStep, window);
        if (!rate)
            return std::unexpected(std::move(rate.error()));
        auto const rateKey = Star::format("client_{}_update", id);
        while (!stop.stop_requested()) {
            services.logMap.set_value(rateKey, Star::format("{:4.2f}Hz", rate->rate()));
            auto retiring = [&] {
                auto binding = startup ? startup->bind() : services.content.pin();
                return update(SimulationClock::client(timing), stop);
            }();
            startup.reset();
            if (!retiring)
                return std::unexpected(std::move(retiring.error()));
            if (*retiring || wait_(rate->spare_time(rate->tick()), stop))
                break;
            // Sample the next dt and pacing target together, after the wait.
            timing = services.timing.client_snapshot();
            if (auto changed = retarget_(*rate, timing.timeStep); !changed)
                return changed;
        }
        return {};
    }

    void signal_activity() {
        std::lock_guard lock(control_);
        // Foreground pacing waits only for stop. Retain arrivals across the
        // activity snapshot, but do not interrupt that wait for every message.
        if (!std::exchange(activity_, true) && parked_)
            wake_.notify_one();
    }

    template <typename Update, typename Sync, typename Adjust, typename Activity>
    [[nodiscard]] std::expected<void, StarException>
    run_server(WorldServices const& services, TickRateApproacher& rate,
               std::atomic<bool> const& failed, Update&& update, Sync&& sync, Adjust&& adjust,
               Activity&& activity) {
        auto stop = stopSource_.get_token();
        // Close pending continuations outside the lock before withdrawing the
        // handle. A subsequent launch constructs a new queue on its own worker.
        auto withdraw = make_scope_exit([&] {
            std::lock_guard lock(control_);
            scheduler_.reset();
        });
        OwnerQueue queue(OwnerDomain::Simulation);
        {
            std::lock_guard lock(control_);
            scheduler_ = queue.scheduler();
        }
        while (!stop.stop_requested() && !failed) {
            double spareTime;
            auto& budget = services.execution.world_budget();
            auto [foreground, expired] = activity();
            {
                WorldBudget::Turn turn(budget, foreground, stop);
                if (!turn || failed)
                    break;
                auto binding = services.content.pin();
                if (auto drained = queue.drain(); !drained)
                    return drained;
                if (auto updated = update(); !updated)
                    return updated;
                // Server dt was sampled inside the world lock. Refresh the rate
                // after callbacks, and charge storage sync against spare time.
                if (auto changed = retarget_(rate, services.timing.server_time_step()); !changed)
                    return changed;
                rate.tick();
                if (auto synced = sync(); !synced)
                    return synced;
                spareTime = rate.spare_time();
            }
            adjust(spareTime);
            // Retain fixed simulation steps. Only park worlds with no clients;
            // an expired world still services owner continuations periodically.
            if (!foreground && (expired || budget.saturated())) {
                std::unique_lock lock(control_);
                parked_ = true;
                wake_.wait_for(lock, std::chrono::milliseconds(expired ? 100 : 33),
                               [&] { return activity_ || stop.stop_requested(); });
                parked_ = false;
                activity_ = false;
                if (stop.stop_requested())
                    break;
            } else if (wait_(spareTime, stop))
                break;
        }
        return {};
    }
private:
    [[nodiscard]] static std::expected<void, StarException> retarget_(TickRateApproacher& rate,
                                                                      double step);
    [[nodiscard]] bool wait_(double spareTime, std::stop_token const& stop);

    mutable std::recursive_mutex control_;
    std::condition_variable_any wake_;
    bool activity_ = false;
    bool parked_ = false;
    std::stop_source stopSource_;
    std::shared_ptr<std::atomic<bool> const> pause_;
    std::optional<ContentSnapshot> startup_;
    std::optional<OwnerScheduler> scheduler_;
};
}  // namespace Star

export module star.simulation_runtime;
export namespace Star {
using ::Star::SimulationRuntime;
}  // namespace Star
