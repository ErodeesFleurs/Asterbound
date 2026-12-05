module;
import std;
import star.format;
import star.list;

namespace Star {

// Independent observers track retained events with a cursor, without consuming them.
template <typename T>
requires std::is_object_v<T>
class ObserverStream {
    using Entry = std::pair<std::uint64_t, T>;
public:
    // History is measured in steps, not event count. A zero window retains nothing.
    explicit ObserverStream(std::uint64_t historyLimit = 0) : historyLimit_(historyLimit) {}

    std::uint64_t history_limit() const {
        return historyLimit_;
    }

    void set_history_limit(std::uint64_t historyLimit = 0) {
        historyLimit_ = historyLimit;
        prune_();
    }

    void push_back(T const& value)
    requires std::constructible_from<T, T const&>
    {
        append_(value);
    }

    void push_back(T&& value)
    requires std::constructible_from<T, T&&>
    {
        append_(std::move(value));
    }

    void tick(std::uint64_t delta = 1) {
        nextStep_ = advanced_step_(delta);
        prune_();
    }

    // Return an independent snapshot together with the cursor for the next query.
    [[nodiscard]] std::pair<List<T>, std::uint64_t> query(std::uint64_t since = 0) const
    requires std::constructible_from<T, T const&>
    {
        auto entries = entries_since_(since);
        List<T> result;
        result.reserve(entries.size());
        for (auto const& entry : entries)
            result.emplace_back(entry.second);
        return {std::move(result), nextStep_};
    }

    // Synchronously borrow each event. The callback must not mutate this stream
    // or retain references to its events.
    template <typename U, typename Transform>
    requires(std::constructible_from<U, U &&> || std::constructible_from<U, U const&>) &&
            requires(Transform& transform, T const& event) {
                { std::invoke(transform, event) } -> std::same_as<std::expected<U, StarException>>;
            }
    [[nodiscard]] std::expected<std::pair<List<U>, std::uint64_t>, StarException>
    transform_since(std::uint64_t since, Transform&& transform) const {
        auto entries = entries_since_(since);
        List<U> result;
        result.reserve(entries.size());
        for (auto const& entry : entries) {
            auto projected = std::invoke(transform, entry.second);
            if (!projected)
                return std::unexpected(std::move(projected).error());
            if constexpr (std::constructible_from<U, U&&>)
                result.emplace_back(*std::move(projected));
            else
                result.emplace_back(std::as_const(*projected));
        }
        return std::expected<std::pair<List<U>, std::uint64_t>, StarException>(std::in_place,
                                                                               std::move(result),
                                                                               nextStep_);
    }

    void reset() {
        nextStep_ = 0;
        values_.clear();
    }
private:
    std::uint64_t advanced_step_(std::uint64_t delta) const {
        if (delta > std::numeric_limits<std::uint64_t>::max() - nextStep_)
            Star::fatal_error("ObserverStream cursor exhausted", false);
        return nextStep_ + delta;
    }

    template <typename Value>
    requires std::constructible_from<T, Value&&>
    void append_(Value&& value) {
        auto nextStep = advanced_step_(1);
        if (historyLimit_ == 0) {
            nextStep_ = nextStep;
            return;
        }
        values_.emplace_back(nextStep_, std::forward<Value>(value));
        nextStep_ = nextStep;
        prune_();
    }

    void prune_() {
        auto oldest = nextStep_ - std::min(nextStep_, historyLimit_);
        while (!values_.empty() && values_.front().first < oldest)
            values_.pop_front();
    }

    auto entries_since_(std::uint64_t since) const {
        auto end = values_.end();
        auto first = end;
        if (since < nextStep_ && !values_.empty()) {
            first = since <= values_.front().first
                        ? values_.begin()
                        : std::ranges::lower_bound(values_, since, {}, &Entry::first);
        }
        return std::ranges::subrange(first, end);
    }

    std::uint64_t historyLimit_;
    std::uint64_t nextStep_ = 0;
    Deque<Entry> values_;
};

}  // namespace Star

export module star.observer_stream;

export namespace Star {
using ::Star::ObserverStream;
}
