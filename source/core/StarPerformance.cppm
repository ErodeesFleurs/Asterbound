module;
import std;
export module star.performance;

export namespace Star::Performance {
using Clock = std::chrono::steady_clock;
using Ns = std::chrono::nanoseconds;

enum class Metric : std::uint8_t {
    Tick,
    Timers,
    Entities,
    Scripts,
    Damage,
    Environment,
    Blocks,
    Storage,
    Effects,
    Removal,
    Replies,
    Replication,
    Finish,
    Queue,
    Work,
    Join,
    WorkerIdle,
    Wake,
    Load,
    Generate,
    Save,
    Encode,
    Compress,
    BatchSubmit,
    BatchQueue,
    BatchCompute,
    BatchBarrier,
    MotionPlan,
    SnapshotBuild,
    MotionClassify,
    MotionEnvironment,
    EntityOrder,
    EntityCommit,
    EntityNative,
    EntityCallback,
    EntityRefresh,
    FlightMotion,
    FlightShared,
    FlightEffects,
    FlightPublish,
    WorldDrain,
    WorldDiagnostic,
    ThreadDiagnostic,
    SectorDecode,
    SectorActivation,
    NavigationSearch,
    MonsterAI,
    NpcAI,
    LuaCall,
    LuaCallback,
    LuaGCStep,
    LuaGCFull,
    SaveCapture,
    SaveEncode,
    SaveWrite,
    SaveCommit,
    SaveWait,
    WorldAdmission,
    WorldTurn,
    PendingBytes,
    Allocations,
    ScratchBytes,
    BatchHelpers,
    BatchAssisted,
    BatchUtilization,
    SnapshotHit,
    DamageCandidates,
    DamageSkipped,
    EventCandidates,
    EventSkipped,
    EventDeferred,
    PrefetchHit,
    PrefetchMiss,
    PrefetchDuplicate,
    PrefetchCancelled,
    ResidentTileBytes,
    PendingTileSaveBytes,
    PrefetchReservedBytes,
    ResidentEntities,
    NavigationNodes,
    NavigationCacheHit,
    NavigationDeferred,
    LuaAllocations,
    LuaGrowthBytes,
    SaveCoalesced,
    SaveCleanTiles,
    SaveCleanEntities,
    SaveCleanMetadata,
    SaveEncodedBytes,
    SaveInsertedBytes,
    SaveSnapshotBytes,
    SaveSpill,
    WorldDemand,
    WorldIo,
    WorldMemory,
    Count
};

struct TraceSummary {
    std::string_view name;
    std::string_view unit;
    std::size_t count;
    std::optional<std::int64_t> sum;
    std::int64_t p50;
    std::int64_t p95;
    std::int64_t p99;
    std::int64_t max;
};

// Sorts the retained samples in place. A sum outside the signed range is reported as null.
std::optional<TraceSummary> summarize(Metric metric, std::span<std::int64_t> samples);

struct Event {
    Metric metric;
    Clock::time_point start;
    std::int64_t value;
    std::uint64_t correlation;
};

template <std::size_t Capacity>
class Ring {
    static_assert(Capacity > 0);
    std::array<Event, Capacity> events_{};
    std::size_t total_ = 0;
public:
    void push(Event event) noexcept {
        events_[total_++ % Capacity] = event;
    }
    std::size_t overwritten() const noexcept {
        return total_ - std::min(total_, Capacity);
    }
    void visit(auto&& visitor) const {
        for (auto i = overwritten(); i < total_; ++i)
            visitor(events_[i % Capacity]);
    }
};

extern bool const enabled;
inline thread_local constinit std::uint64_t allocations = 0;
void record(Event event);
inline void duration(Metric metric, Clock::time_point start, Clock::time_point end,
                     std::uint64_t correlation = 0) {
    if (enabled)
        record({metric, start, std::chrono::duration_cast<Ns>(end - start).count(), correlation});
}
inline void counter(Metric metric, std::int64_t value, std::uint64_t correlation = 0) {
    if (enabled)
        record({metric, Clock::now(), value, correlation});
}
class Span {
    Metric metric_;
    Clock::time_point start_;
public:
    explicit Span(Metric metric)
        : metric_(metric),
          start_(enabled ? Clock::now() : Clock::time_point{}) {}
    Span(Span const&) = delete;
    ~Span() {
        if (enabled)
            duration(metric_, start_, Clock::now());
    }
};
}  // namespace Star::Performance
