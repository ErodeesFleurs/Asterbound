module;
import std;
module star.performance;

namespace Star::performance {
namespace {
constexpr std::array NAMES{"tick",
                           "timers",
                           "entities",
                           "scripts",
                           "damage",
                           "environment",
                           "blocks",
                           "storage",
                           "effects",
                           "removal",
                           "replies",
                           "replication",
                           "finish",
                           "task.queue",
                           "task.work",
                           "task.join",
                           "worker.idle",
                           "worker.wake",
                           "sector.load",
                           "sector.generate",
                           "sector.save",
                           "net.encode",
                           "net.compress",
                           "batch.submit",
                           "batch.queue",
                           "batch.compute",
                           "batch.barrier",
                           "motion.plan",
                           "snapshot.build",
                           "motion.classify",
                           "motion.environment",
                           "entity.order",
                           "entity.commit",
                           "entity.native",
                           "entity.callback",
                           "entity.refresh",
                           "flight.motion",
                           "flight.shared",
                           "flight.effects",
                           "flight.publish",
                           "world.drain",
                           "world.diagnostic",
                           "thread.diagnostic",
                           "sector.decode",
                           "sector.activation",
                           "navigation.search",
                           "monster.ai",
                           "npc.ai",
                           "collision.query",
                           "collision.solve",
                           "status.update",
                           "lua.call",
                           "lua.callback",
                           "lua.gc_step",
                           "lua.gc_full",
                           "save.capture",
                           "save.encode",
                           "save.write",
                           "save.commit",
                           "save.wait",
                           "world.admission",
                           "world.turn",
                           "lua.entity_query",
                           "lua.query_geometry",
                           "lua.query_sort",
                           "lua.query_table",
                           "damage.catalog",
                           "damage.request_status",
                           "damage.actor_hook",
                           "lua.line_tile_collision",
                           "lua.line_collision",
                           "behavior.action",
                           "behavior.decorator",
                           "behavior.parameters",
                           "behavior.thread",
                           "behavior.resume",
                           "actor.target_validation",
                           "actor.motion",
                           "net.pending_bytes",
                           "behavior.nodes",
                           "behavior.board_reads",
                           "behavior.board_writes",
                           "actor.path_requests",
                           "actor.path_reused",
                           "actor.masters",
                           "lua.query_candidates",
                           "lua.query_results",
                           "tick.allocations",
                           "tick.scratch_peak_bytes",
                           "batch.helpers",
                           "batch.assisted",
                           "batch.utilization",
                           "snapshot.hit",
                           "damage.candidates",
                           "damage.active",
                           "damage.skipped",
                           "events.candidates",
                           "events.skipped",
                           "events.deferred",
                           "prefetch.hit",
                           "prefetch.miss",
                           "prefetch.duplicate",
                           "prefetch.cancelled",
                           "world.resident_tile_bytes",
                           "world.pending_tile_save_bytes",
                           "prefetch.reserved_bytes",
                           "world.resident_entities",
                           "navigation.nodes",
                           "navigation.cache_hit",
                           "navigation.deferred",
                           "lua.allocations",
                           "lua.growth_bytes",
                           "save.coalesced",
                           "save.clean_tiles",
                           "save.clean_entities",
                           "save.clean_metadata",
                           "save.encoded_bytes",
                           "save.inserted_bytes",
                           "save.snapshot_bytes",
                           "save.spill",
                           "world.demand",
                           "world.pending_io",
                           "world.memory",
                           "entity.visited",
                           "entity.updated",
                           "entity.native_updates",
                           "tile.object_updates",
                           "tile.plant_updates",
                           "drop.native_updates",
                           "drop.full_stack_skips",
                           "entity.fallback",
                           "spatial.checked",
                           "spatial.changed",
                           "activity.woken",
                           "view.rebuild",
                           "component.lookups",
                           "replication.candidates"};
static_assert(NAMES.size() == std::size_t(Metric::Count));

constexpr std::string_view unit(Metric metric) {
    switch (metric) {
        case Metric::PendingBytes:
        case Metric::ScratchBytes:
        case Metric::ResidentTileBytes:
        case Metric::PendingTileSaveBytes:
        case Metric::PrefetchReservedBytes:
        case Metric::LuaGrowthBytes:
        case Metric::SaveEncodedBytes:
        case Metric::SaveInsertedBytes:
        case Metric::SaveSnapshotBytes:
        case Metric::WorldMemory:
            return "bytes";
        case Metric::Allocations:
        case Metric::LuaAllocations:
            return "allocations";
        case Metric::BatchUtilization:
            return "permille";
        default:
            return metric < Metric::PendingBytes ? "ns" : "count";
    }
}

// Each slot has one writer. Threads that exit leave their history for the final report.
struct Recorder {
    std::string path;
    std::mutex registration;
    std::vector<std::unique_ptr<Ring<8192>>> threads;
    std::size_t droppedThreads = 0;
    using Slot = std::optional<std::reference_wrapper<Ring<8192>>>;
    Slot attach() {
        std::lock_guard lock(registration);
        if (threads.size() == 256) {
            ++droppedThreads;
            return {};
        }
        return std::ref(*threads.emplace_back(std::make_unique<Ring<8192>>()));
    }

    // The engine joins workers before process teardown. No formatting on producer threads.
    ~Recorder() {
        std::ofstream out(path, std::ios::binary);
        out.imbue(std::locale::classic());
        out << "{\"traceEvents\":[";
        std::array<std::vector<std::int64_t>, NAMES.size()> samples;
        std::size_t lost = 0;
        bool first = true;
        for (std::size_t i = 0; i < threads.size(); ++i) {
            lost += threads[i]->overwritten();
            threads[i]->visit([&](Event const& event) {
                auto index = std::size_t(event.metric);
                samples[index].push_back(event.value);
                if (!std::exchange(first, false))
                    out << ',';
                auto stamp = std::chrono::duration_cast<Ns>(event.start.time_since_epoch());
                out << "{\"pid\":1,\"tid\":" << i + 1 << ",\"name\":\"" << NAMES[index]
                    << "\",\"ts\":" << stamp.count() / 1000;
                if (event.metric >= Metric::PendingBytes) {
                    out << ",\"ph\":\"C\",\"id\":"
                        << (event.metric == Metric::PendingBytes ? event.correlation : i + 1);
                    if (event.metric >= Metric::EntityVisited)
                        out << ",\"step\":" << event.correlation;
                    out << ",\"args\":{\"value\":" << event.value;
                } else
                    out << ",\"ph\":\"X\",\"dur\":" << static_cast<double>(event.value) / 1000.0
                        << ",\"args\":{\"id\":" << event.correlation;
                out << "}}";
            });
        }
        out << "],\"overwritten\":" << lost << ",\"dropped_threads\":" << droppedThreads
            << ",\"summary\":{";
        first = true;
        for (std::size_t i = 0; i < NAMES.size(); ++i) {
            auto summary = summarize(static_cast<Metric>(i), samples[i]);
            if (!summary)
                continue;
            if (!std::exchange(first, false))
                out << ',';
            out << '"' << summary->name << "\":{\"count\":" << summary->count << ",\"unit\":\""
                << summary->unit << "\",\"sum\":";
            if (summary->sum)
                out << *summary->sum;
            else
                out << "null";
            out << ",\"p50\":" << summary->p50 << ",\"p95\":" << summary->p95
                << ",\"p99\":" << summary->p99 << ",\"max\":" << summary->max << '}';
        }
        out << "}}\n";
        if (!out.flush())
            std::cerr << "Failed to write ASTERBOUND_TRACE: " << path << '\n';
    }
};
auto const TRACE_PATH = [] {
    auto path = std::getenv("ASTERBOUND_TRACE");
    return path ? std::string(path) : std::string{};
}();
}  // namespace

void EntityWork::publish(std::uint64_t step) const {
    auto now = Clock::now();
    auto emit = [&](Metric metric, std::int64_t value) { record({metric, now, value, step}); };
    emit(Metric::EntityVisited, visited);
    emit(Metric::EntityUpdated, updated);
    emit(Metric::NativeUpdates, native);
    emit(Metric::ObjectUpdates, objects);
    emit(Metric::PlantUpdates, plants);
    emit(Metric::DropUpdates, drops);
    emit(Metric::FullStackSkips, fullStacks);
    emit(Metric::EntityFallback, fallback);
    emit(Metric::SpatialChecked, checked);
    emit(Metric::SpatialChanged, changed);
    emit(Metric::ActivityWoken, woken);
    emit(Metric::ViewRebuild, rebuilds);
    emit(Metric::ComponentLookups, lookups);
    emit(Metric::ReplicationCandidates, candidates);
}

std::optional<TraceSummary> summarize(Metric metric, std::span<std::int64_t> samples) {
    if (samples.empty() || metric >= Metric::Count)
        return {};
    std::ranges::sort(samples);
    auto percentile = [&](std::size_t p) { return samples[(samples.size() * p - 1) / 100]; };
    using Limits = std::numeric_limits<std::int64_t>;
    std::optional<std::int64_t> sum{0};
    // Prefer the opposite sign so cancellation cannot cause an intermediate overflow.
    auto remaining = samples;
    while (!remaining.empty()) {
        bool fromFront = *sum >= 0;
        auto value = fromFront ? remaining.front() : remaining.back();
        remaining = fromFront ? remaining.subspan(1) : remaining.first(remaining.size() - 1);
        if ((value > 0 && *sum > Limits::max() - value) ||
            (value < 0 && *sum < Limits::min() - value)) {
            sum.reset();
            break;
        }
        *sum += value;
    }
    return TraceSummary{NAMES[std::size_t(metric)],
                        unit(metric),
                        samples.size(),
                        sum,
                        percentile(50),
                        percentile(95),
                        percentile(99),
                        samples.back()};
}

bool const ENABLED = !TRACE_PATH.empty();
void record(Event event) {
    if (!ENABLED)
        return;
    if (gMetricTotals) {
        auto index = std::size_t(event.metric);
        gMetricTotals->values[index] += event.value;
        ++gMetricTotals->calls[index];
    }
    static Recorder recorder{TRACE_PATH, {}, {}, 0};
    thread_local auto slot = recorder.attach();
    if (slot)
        slot->get().push(event);
}
}  // namespace Star::performance
