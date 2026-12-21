module;
import std;

namespace Star {

// Runtime-wide soft limits. These counters measure retained payloads and
// reservations, not allocator overhead or temporary codec scratch. They never
// synchronize access to storage or gate an authoritative read or write.
class WorldPressure {
public:
    WorldPressure() = default;

    std::size_t resident_bytes() const noexcept {
        return resident_.load(std::memory_order_relaxed);
    }
    std::size_t pending_io() const noexcept {
        return pending_.load(std::memory_order_relaxed);
    }
    bool memory_pressure() const noexcept {
        return resident_bytes() >= RESIDENT_LIMIT;
    }
    bool storage_pressure() const noexcept {
        return memory_pressure() || pending_io() >= IO_LIMIT;
    }

    // Owner-only, except for independent reservations held by worker requests.
    class Reservation {
    public:
        explicit Reservation(WorldPressure& pressure, std::size_t bytes = 0) noexcept
            : pressure_(pressure) {
            resize(bytes);
        }
        Reservation(Reservation const&) = delete;
        Reservation& operator=(Reservation const&) = delete;
        ~Reservation() {
            resize(0);
        }
        void resize(std::size_t bytes) noexcept {
            if (bytes != bytes_) {
                // Unsigned subtraction also represents a decrease modulo size_t.
                pressure_.resident_.fetch_add(bytes - bytes_, std::memory_order_relaxed);
                bytes_ = bytes;
            }
        }

    private:
        WorldPressure& pressure_;
        std::size_t bytes_ = 0;
    };

    class Save {
    public:
        explicit Save(WorldPressure& pressure) noexcept : pressure_(pressure) {
            pressure_.pending_.fetch_add(1, std::memory_order_relaxed);
        }
        Save(Save const&) = delete;
        Save& operator=(Save const&) = delete;
        ~Save() {
            pressure_.pending_.fetch_sub(1, std::memory_order_relaxed);
        }

    private:
        WorldPressure& pressure_;
    };

private:
    // Two default world tile budgets; keep IO headroom for demand reads.
    static constexpr std::size_t RESIDENT_LIMIT = 512u << 20;
    static constexpr std::size_t IO_LIMIT = 2;
    std::atomic<std::size_t> resident_{0};
    std::atomic<std::size_t> pending_{0};
};

}  // namespace Star

export module star.world_pressure;
export namespace Star {
using ::Star::WorldPressure;
}
