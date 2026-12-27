module;
import std;
import star.algorithm;
import star.format;
import star.json;
import star.logging;
import star.map;
import star.message_types;
import star.string;
import star.rpc_promise;

namespace Star {

template <typename Key>
class EntityMessagePromiseQueue {
public:
    bool empty() const {
        return entries_.empty();
    }

    void insert_or_assign(Key const& key, RpcPromise<Json> promise) {
        auto generation = ++generation_;
        RpcPromise<Json> retired;
        auto [where, inserted] = entries_.try_emplace(key, generation, std::move(promise));
        if (!inserted) {
            retired = std::exchange(where->second.promise, std::move(promise));
            where->second.generation = generation;
        }
    }

    template <typename Predicate>
    void discard_if(Predicate&& matches) {
        // Release captures after detaching all matching registrations.
        std::vector<RpcPromise<Json>> retired;
        for (auto it = entries_.begin(); it != entries_.end();) {
            if (matches(it->first)) {
                retired.push_back(std::move(it->second.promise));
                it = entries_.erase(it);
            } else {
                ++it;
            }
        }
    }

    void clear() {
        // A callback may clear the queue mid-drain, but cannot reset its scratch
        // or allow a newly registered key to match an old generation.
        auto retired = std::exchange(entries_, {});
    }

    template <typename Deliver>
    [[nodiscard]] std::expected<void, StarException> drain(Logger& logger, Deliver&& deliver) {
        // A nested update leaves both the current snapshot and new work alone.
        if (draining_ || entries_.empty())
            return {};
        draining_ = true;
        auto done = make_scope_exit([this] {
            snapshot_.clear();
            draining_ = false;
        });
        for (auto const& [key, entry] : entries_)
            snapshot_.emplace_back(key, entry.generation);

        for (auto const& [key, generation] : snapshot_) {
            RpcPromise<Json> promise;
            {
                auto it = entries_.find(key);
                if (it == entries_.end() || it->second.generation != generation)
                    continue;
                promise = it->second.promise;
            }
            // Progress can replace this registration or clear the entire world.
            auto observed = promise.poll_result();
            if (observed && !*observed)
                continue;
            if (!observed) {
                // Do not report a stale diagnostic. Logging can itself reenter,
                // so check the registration again before consuming it.
                if (auto it = entries_.find(key);
                    it == entries_.end() || it->second.generation != generation)
                    continue;
                if (auto recovered = recover_entity_message_error(logger,
                                                                   std::move(observed.error()));
                    !recovered)
                    return recovered;
            }
            auto it = entries_.find(key);
            if (it == entries_.end() || it->second.generation != generation)
                continue;
            entries_.erase(it);
            if (observed)
                deliver(key, **std::move(observed));
            else
                deliver(key, std::unexpected(String(ENTITY_MESSAGE_FAILURE)));
        }
        return {};
    }
private:
    struct Entry {
        std::uint64_t generation;
        RpcPromise<Json> promise;
    };

    HashMap<Key, Entry> entries_;
    std::vector<std::pair<Key, std::uint64_t>> snapshot_;
    std::uint64_t generation_ = 0;
    bool draining_ = false;
};

}  // namespace Star

export module star.entity_message_promise_queue;

export namespace Star {
using ::Star::EntityMessagePromiseQueue;
}
