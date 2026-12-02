module;
import std;
import star.format;
import star.net_compatibility;
import star.list;
import star.data_stream;

import star.net_element;

import star.algorithm;
namespace Star {

// NetElement that sends signals during delta writes that can be received by
// slaves.  It has no 'state', and nothing is sent during a store / load, and
// it only keeps past signals for a maximum number of versions.  Thus, it is
// not appropriate to use to send updates to long term states, only for event
// like things that are not harmful if missed.
template <typename Signal>
class NetElementSignal : public NetElement {
public:
    NetElementSignal(std::size_t maxSignalQueue = 32);

    void init_net_version(std::optional<std::reference_wrapper<NetElementVersion const>> version =
                              std::nullopt) override;

    [[nodiscard]] std::expected<void, StarException>
    net_store(DataStream& ds, NetCompatibilityRules rules = {}) const override;
    [[nodiscard]] std::expected<void, StarException> net_load(DataStream& ds,
                                                              NetCompatibilityRules rules) override;

    [[nodiscard]] std::expected<void, StarException>
    enable_net_interpolation(float extrapolationHint = 0.0f) override;
    [[nodiscard]] std::expected<void, StarException> disable_net_interpolation() override;
    [[nodiscard]] std::expected<void, StarException> tick_net_interpolation(float dt) override;

    [[nodiscard]] std::expected<bool, StarException>
    write_net_delta(DataStream& ds, std::uint64_t fromVersion,
                    NetCompatibilityRules rules = {}) const override;
    [[nodiscard]] std::expected<void, StarException>
    read_net_delta(DataStream& ds, float interpolationTime = 0.0f,
                   NetCompatibilityRules rules = {}) override;

    void send(Signal signal);
    List<Signal> receive();
private:
    struct SignalEntry {
        std::uint64_t version;
        Signal signal;
        bool received;
    };

    std::size_t maxSignalQueue_;
    std::optional<std::reference_wrapper<NetElementVersion const>> netVersion_ = std::nullopt;
    bool netInterpolationEnabled_ = false;
    Deque<SignalEntry> signals_;
    Deque<std::pair<float, Signal>> pendingSignals_;
};

template <typename Signal>
NetElementSignal<Signal>::NetElementSignal(std::size_t maxSignalQueue) {
    maxSignalQueue_ = maxSignalQueue;
}

template <typename Signal>
void NetElementSignal<Signal>::init_net_version(
    std::optional<std::reference_wrapper<NetElementVersion const>> version) {
    netVersion_ = version;
    signals_.clear();
}

template <typename Signal>
[[nodiscard]] std::expected<void, StarException>
NetElementSignal<Signal>::net_store(DataStream&, NetCompatibilityRules) const {
    return {};
}

template <typename Signal>
[[nodiscard]] std::expected<void, StarException>
NetElementSignal<Signal>::net_load(DataStream&, NetCompatibilityRules) {
    return {};
}

template <typename Signal>
[[nodiscard]] std::expected<void, StarException>
NetElementSignal<Signal>::enable_net_interpolation(float) {
    netInterpolationEnabled_ = true;
    return {};
}

template <typename Signal>
[[nodiscard]] std::expected<void, StarException>
NetElementSignal<Signal>::disable_net_interpolation() {
    netInterpolationEnabled_ = false;
    for (auto& p : std::exchange(pendingSignals_, {}))
        send(std::move(p.second));
    return {};
}

template <typename Signal>
[[nodiscard]] std::expected<void, StarException>
NetElementSignal<Signal>::tick_net_interpolation(float dt) {
    for (auto& p : pendingSignals_)
        p.first -= dt;

    while (!pendingSignals_.empty() && pendingSignals_.front().first <= 0.0f) {
        send(std::move(pendingSignals_.front().second));
        pendingSignals_.pop_front();
    }
    return {};
}

template <typename Signal>
[[nodiscard]] std::expected<bool, StarException>
NetElementSignal<Signal>::write_net_delta(DataStream& ds, std::uint64_t fromVersion,
                                          NetCompatibilityRules rules) const {
    if (!check_with_rules(rules))
        return false;
    std::size_t numToWrite = 0;
    for (auto const& p : signals_) {
        if (p.version >= fromVersion)
            ++numToWrite;
    }
    if (numToWrite == 0)
        return false;

    {
        auto result = ds.write_vlq_u(numToWrite);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }

    for (auto const& p : signals_) {
        if (p.version >= fromVersion) {
            auto result = ds.write(p.signal);
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
    }

    return true;
}

template <typename Signal>
[[nodiscard]] std::expected<void, StarException>
NetElementSignal<Signal>::read_net_delta(DataStream& ds, float interpolationTime,
                                         NetCompatibilityRules rules) {
    if (!check_with_rules(rules))
        return {};
    auto count = ds.read_vlq_u();
    if (!count)
        return std::unexpected(std::move(count.error()));
    std::size_t numToRead = *count;
    for (std::size_t i = 0; i < numToRead; ++i) {
        Signal s;
        {
            auto result = ds.read(s);
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
        if (netInterpolationEnabled_ && interpolationTime > 0.0f) {
            if (!pendingSignals_.empty() && pendingSignals_.back().first > interpolationTime) {
                for (auto& p : std::exchange(pendingSignals_, {}))
                    send(std::move(p.second));
            }
            pendingSignals_.push_back({interpolationTime, std::move(s)});
        } else {
            send(std::move(s));
        }
    }
    return {};
}

template <typename Signal>
void NetElementSignal<Signal>::send(Signal signal) {
    signals_.emplace_back(netVersion_ ? netVersion_->get().current() : 0, std::move(signal), false);
    while (signals_.size() > maxSignalQueue_)
        signals_.pop_front();
}

template <typename Signal>
List<Signal> NetElementSignal<Signal>::receive() {
    List<Signal> received;
    for (auto& p : signals_) {
        if (!p.received) {
            received.push_back(p.signal);
            p.received = true;
        }
    }
    return received;
}

}  // namespace Star

export module star.net_element_signal;

export namespace Star {
using ::Star::NetElementSignal;
}
