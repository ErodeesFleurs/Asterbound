module;
import std;

namespace Star {

template <std::size_t size>
using PerfectSlot =
    std::conditional_t<size <= 255, std::uint8_t,
                       std::conditional_t<size <= 65535, std::uint16_t, std::uint32_t>>;

// The builder consumes fingerprints only. Callers must still compare the selected key:
// a perfect placement says nothing about keys outside the construction set.
template <std::size_t size>
class PerfectHashIndex {
    static_assert(size > 0 && size < (1u << 30));
    static constexpr std::size_t BUCKETS = (size + 1) / 2;
    static constexpr std::size_t SLOTS = size + (size + 3) / 4;
    static constexpr std::uint32_t DIRECT = 1u << 31;

    std::array<std::uint32_t, BUCKETS> offsets_{};
    std::array<PerfectSlot<size>, SLOTS> slots_{};
    std::uint32_t seed_{};

    static constexpr std::uint64_t mix_(std::uint64_t x) noexcept {
        x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
        x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
        return x ^ (x >> 31);
    }

    constexpr std::size_t bucket_(std::uint64_t key) const noexcept {
        return mix_(key + seed_) % BUCKETS;
    }
    static constexpr std::size_t slot_(std::uint64_t key, std::uint32_t offset) noexcept {
        return mix_(key + 0x9e3779b97f4a7c15ULL * offset) % SLOTS;
    }

    consteval bool place_(std::array<std::uint64_t, size> const& keys) {
        struct Bucket {
            std::size_t first = size;
            std::size_t count = 0;
            std::size_t id = 0;
        };
        std::array<Bucket, BUCKETS> buckets{};
        std::array<std::size_t, size> next{};
        for (std::size_t i = 0; i < size; ++i) {
            auto id = bucket_(keys[i]);
            auto& bucket = buckets[id];
            bucket.id = id;
            next[i] = bucket.first;
            bucket.first = i;
            ++bucket.count;
        }
        std::sort(buckets.begin(), buckets.end(), [](auto a, auto b) {
            return a.count != b.count ? a.count > b.count : a.id < b.id;
        });
        slots_.fill(size);
        std::size_t freeSlot = 0;
        for (auto [first, count, id] : buckets) {
            if (!count)
                break;
            if (count == 1) {
                while (slots_[freeSlot] != size)
                    ++freeSlot;
                offsets_[id] = DIRECT | static_cast<std::uint32_t>(freeSlot);
                slots_[freeSlot] = static_cast<PerfectSlot<size>>(first);
                continue;
            }
            for (std::uint32_t offset = 1;; ++offset) {
                if (offset > 256)
                    return false;
                auto i = first;
                for (; i != size; i = next[i]) {
                    auto& slot = slots_[slot_(keys[i], offset)];
                    if (slot != size)
                        break;
                    slot = static_cast<PerfectSlot<size>>(i);
                }
                if (i == size) {
                    offsets_[id] = offset;
                    break;
                }
                for (auto j = first; j != i; j = next[j])
                    slots_[slot_(keys[j], offset)] = size;
            }
        }
        return true;
    }
public:
    constexpr std::size_t lookup(std::uint64_t key) const noexcept {
        auto offset = offsets_[bucket_(key)];
        return slots_[offset & DIRECT ? offset & ~DIRECT : slot_(key, offset)];
    }

    static consteval std::optional<PerfectHashIndex>
    build(std::array<std::uint64_t, size> const& keys) {
        for (std::uint32_t seed = 0; seed < 8; ++seed) {
            PerfectHashIndex result;
            result.seed_ = seed;
            if (!result.place_(keys))
                continue;
            for (std::size_t i = 0; i < size; ++i)
                if (result.lookup(keys[i]) != i)
                    return std::nullopt;
            return result;
        }
        return std::nullopt;
    }
};

}  // namespace Star

export module star.perfect_hash;
export namespace Star {
using ::Star::PerfectHashIndex;
using ::Star::PerfectSlot;
}  // namespace Star
