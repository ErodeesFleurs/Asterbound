module;
import std;
import star.format;

namespace Star::detail {

template <typename Change>
class NetChangeHistory {
    static constexpr std::uint64_t WINDOW = 100;
    using Entry = std::pair<std::uint64_t, Change>;
    std::deque<Entry> entries_;
    std::uint64_t floor_ = 0;
public:
    void reset(std::uint64_t floor = 0) {
        entries_.clear();
        floor_ = floor;
    }

    void append(std::uint64_t version, Change&& change) {
        if constexpr (DEBUG_ENABLED)
            star_assert_failed(entries_.empty() || entries_.back().first <= version);
        entries_.emplace_back(version, std::move(change));
        floor_ = version > WINDOW ? version - WINDOW : 0;
        while (entries_.front().first < floor_)
            entries_.pop_front();
    }

    std::uint64_t floor() const {
        return floor_;
    }

    bool has_suffix(std::uint64_t version) const {
        return !entries_.empty() && entries_.back().first >= version;
    }

    auto suffix(std::uint64_t version) const& {
        auto first = std::ranges::lower_bound(entries_, version, {}, &Entry::first);
        return std::ranges::subrange(first, entries_.end()) | std::views::values;
    }
    auto suffix(std::uint64_t) const&& = delete;
};

}  // namespace Star::detail

export module star.net_change_history;

export namespace Star::detail {
using ::Star::detail::NetChangeHistory;
}
