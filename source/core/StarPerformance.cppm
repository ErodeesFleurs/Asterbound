module;
import std;
export module star.performance;

export namespace Star::performance {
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
    CollisionQuery,
    CollisionSolve,
    StatusUpdate,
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
    LuaEntityQuery,
    LuaQueryGeometry,
    LuaQuerySort,
    LuaQueryTable,
    DamageCatalog,
    DamageRequestStatus,
    DamageActorHook,
    LuaLineTileCollision,
    LuaLineCollision,
    BehaviorAction,
    BehaviorDecorator,
    BehaviorParameters,
    BehaviorThread,
    BehaviorResume,
    TargetValidation,
    ActorMotion,
    PendingBytes,
    BehaviorNodes,
    BoardReads,
    BoardWrites,
    ActorPathRequests,
    ActorPathReused,
    ActorMasters,
    LuaQueryCandidates,
    LuaQueryResults,
    Allocations,
    ScratchBytes,
    BatchHelpers,
    BatchAssisted,
    BatchUtilization,
    SnapshotHit,
    DamageCandidates,
    DamageActive,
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
    EntityVisited,
    EntityUpdated,
    NativeUpdates,
    ObjectUpdates,
    PlantUpdates,
    DropUpdates,
    FullStackSkips,
    EntityFallback,
    SpatialChecked,
    SpatialChanged,
    ActivityWoken,
    ViewRebuild,
    ComponentLookups,
    ReplicationCandidates,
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

template <std::size_t capacity>
class Ring {
    static_assert(capacity > 0);
    std::array<Event, capacity> events_{};
    std::size_t total_ = 0;
public:
    void push(Event event) noexcept {
        events_[total_++ % capacity] = event;
    }
    std::size_t overwritten() const noexcept {
        return total_ - std::min(total_, capacity);
    }
    void visit(auto&& visitor) const {
        for (auto i = overwritten(); i < total_; ++i)
            visitor(events_[i % capacity]);
    }
};

extern bool const ENABLED;
// Owner-thread work only. Aggregate before touching the trace ring.
struct EntityWork {
    std::int64_t visited{}, updated{}, native{}, fallback{};
    std::int64_t objects{}, plants{};
    std::int64_t drops{}, fullStacks{};
    std::int64_t checked{}, changed{}, woken{}, rebuilds{}, lookups{}, candidates{};
    void publish(std::uint64_t step) const;
};
inline thread_local constinit EntityWork gEntityWork;
// Optional owner-thread aggregation before the bounded trace ring wraps.
struct MetricTotals {
    std::array<std::int64_t, std::size_t(Metric::Count)> values{};
    std::array<std::uint32_t, std::size_t(Metric::Count)> calls{};
    // Per-turn diagnostics, not trace-ring events for every resource and effect.
    struct StatusWork {
        std::uint64_t rows{}, awake{}, batched{}, effects{}, timers{}, scripts{}, sleepingEffects{};
        std::uint64_t environmentPolls{}, sources{}, allocations{}, environmentAllocations{},
            primaryAllocations{}, effectAllocations{};
    } status;
    struct ActorWork {
        std::uint64_t decisions{}, services{}, sleeps{}, knockouts{}, replicas{}, animations{};
    } actors;
    struct CombatWork {
        std::uint64_t emitters{}, sources{}, candidates{}, eligible{}, queries{}, bodies{},
            batches{}, hits{}, cooldowns{}, admitted{}, applied{}, notifications{}, allocations{},
            lookups{}, requestAllocations{}, statRecomputes{}, requestRecomputes{};
    } combat;
};
inline thread_local constinit std::optional<MetricTotals> gMetricTotals;
inline thread_local constinit std::uint64_t gAllocations = 0;
void record(Event event);
inline void duration(Metric metric, Clock::time_point start, Clock::time_point end,
                     std::uint64_t correlation = 0) {
    if (ENABLED)
        record({metric, start, std::chrono::duration_cast<Ns>(end - start).count(), correlation});
}
inline void counter(Metric metric, std::int64_t value, std::uint64_t correlation = 0) {
    if (ENABLED)
        record({metric, Clock::now(), value, correlation});
}
class Span {
    Metric metric_;
    Clock::time_point start_;
public:
    explicit Span(Metric metric)
        : metric_(metric),
          start_(ENABLED ? Clock::now() : Clock::time_point{}) {}
    Span(Span const&) = delete;
    ~Span() {
        if (ENABLED)
            duration(metric_, start_, Clock::now());
    }
};
}  // namespace Star::performance
