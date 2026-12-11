module;

import std;
import star.format;
import star.json;
import star.string;

namespace Star {

class StatisticsService {
public:
    enum class UnlockResult { Accepted, Retry, Rejected };

    virtual ~StatisticsService() = default;

    // An asynchronous service error takes precedence over readiness.
    [[nodiscard]] virtual std::expected<bool, StarException> status() const = 0;
    // Fixed for the lifetime of the service, independent of readiness.
    virtual bool supports_events() const = 0;

    // refresh() can be called to establish or recover readiness. Use the
    // remaining operations only when status() reports true.
    [[nodiscard]] virtual std::expected<void, StarException> refresh() = 0;

    // False means the service did not accept this name, type, or value.
    // This does not invalidate the local statistic. An unexpected result reports
    // an operation error instead.
    [[nodiscard]] virtual std::expected<bool, StarException>
    set_stat(String const& name, String const& type, Json const& value) = 0;
    // Return fallback when the service has no readable stat of the requested type.
    virtual Json get_stat(String const& name, String const& type, Json fallback = {}) const = 0;

    // False means the service did not handle the event.
    virtual bool report_event(String const& name, Json const& fields) = 0;

    // Accepted means queued by the service, not stored remotely. Retry leaves
    // the unlock pending; Rejected means this service can never accept the name.
    [[nodiscard]] virtual std::expected<UnlockResult, StarException>
    unlock_achievement(String const& name) = 0;
    virtual StringSet achievements_unlocked() const = 0;

    // Success means the service accepted the flush request. A backend may report
    // remote completion or rejection later.
    [[nodiscard]] virtual std::expected<void, StarException> flush() = 0;
    // True means the service accepted the reset, not that it stored it remotely.
    virtual bool reset() = 0;
};

}  // namespace Star

export module star.statistics_service;

export namespace Star {
using ::Star::StatisticsService;
}
