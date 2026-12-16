import std;
import star.content_runtime;
import star.format;
import star.owner_scheduler;
import star.simulation_runtime;
import star.thread;
import star.tick_rate_monitor;

namespace Star {

std::expected<bool, StarException> SimulationRuntime::launch(Thread& worker,
                                                             ContentRuntime& content) {
    if (!stopSource_.stop_possible() || stopSource_.stop_requested())
        stopSource_ = std::stop_source();
    startup_ = content.capture();
    auto started = worker.start();
    if (!started || !*started)
        startup_.reset();
    return started;
}

void SimulationRuntime::request_stop(std::unique_lock<std::recursive_mutex> lock) {
    bool const requested = stopSource_.request_stop();
    lock.unlock();
    if (requested)
        wake_.notify_one();
}

std::optional<OwnerScheduler> SimulationRuntime::scheduler() const {
    std::lock_guard lock(control_);
    return scheduler_;
}

std::expected<TickRateApproacher, StarException> SimulationRuntime::pacing(double step,
                                                                           double window) {
    if (!valid_tick_interval(step) || !valid_tick_interval(window))
        return std::unexpected(StarException("Invalid tick interval or measurement window"));
    return std::expected<TickRateApproacher, StarException>(std::in_place, 1.0 / step, window);
}

std::expected<void, StarException> SimulationRuntime::retarget_(TickRateApproacher& rate,
                                                                double step) {
    if (!valid_tick_interval(step))
        return std::unexpected(StarException("Invalid tick interval or measurement window"));
    rate.set_target_rate(1.0 / step);
    return {};
}

bool SimulationRuntime::wait_(double spareTime, std::stop_token const& stop) {
    auto const spareMs = std::floor(spareTime * 1000);
    if (!(spareMs >= 1))
        return false;
    using Clock = std::chrono::steady_clock;
    auto const now = Clock::now();
    auto const horizon =
        std::chrono::duration_cast<std::chrono::milliseconds>(Clock::time_point::max() - now);
    auto const deadline = spareMs >= static_cast<double>(horizon.count())
                              ? Clock::time_point::max()
                              : now + std::chrono::milliseconds(static_cast<std::int64_t>(spareMs));
    std::unique_lock lock(control_);
    return wake_.wait_until(lock, deadline, [&] { return stop.stop_requested(); });
}

}  // namespace Star
