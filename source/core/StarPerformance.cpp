module;
import std;
module star.performance;

namespace Star::Performance {
namespace {
constexpr std::array names{"tick",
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
                           "net.pending_bytes",
                           "tick.allocations",
                           "tick.scratch_peak_bytes",
                           "batch.helpers",
                           "batch.assisted",
                           "batch.utilization",
                           "snapshot.hit"};
static_assert(names.size() == std::size_t(Metric::Count));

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
        std::array<std::vector<std::int64_t>, names.size()> samples;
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
                out << "{\"pid\":1,\"tid\":" << i + 1 << ",\"name\":\"" << names[index]
                    << "\",\"ts\":" << stamp.count() / 1000;
                if (event.metric >= Metric::PendingBytes)
                    out << ",\"ph\":\"C\",\"id\":"
                        << (event.metric == Metric::PendingBytes ? event.correlation : i + 1)
                        << ",\"args\":{\"value\":" << event.value;
                else
                    out << ",\"ph\":\"X\",\"dur\":" << event.value / 1000.0
                        << ",\"args\":{\"id\":" << event.correlation;
                out << "}}";
            });
        }
        out << "],\"overwritten\":" << lost << ",\"dropped_threads\":" << droppedThreads
            << ",\"summary\":{";
        first = true;
        for (std::size_t i = 0; i < names.size(); ++i) {
            auto& values = samples[i];
            if (values.empty())
                continue;
            std::ranges::sort(values);
            if (!std::exchange(first, false))
                out << ',';
            out << '"' << names[i] << "\":{\"count\":" << values.size() << ",\"unit\":\""
                << (i < std::size_t(Metric::PendingBytes)        ? "ns"
                    : i == std::size_t(Metric::Allocations)      ? "allocations"
                    : i == std::size_t(Metric::BatchUtilization) ? "permille"
                    : i >= std::size_t(Metric::BatchHelpers)     ? "count"
                                                                 : "bytes")
                << '"';
            for (auto p : {50u, 95u, 99u})
                out << ",\"p" << p << "\":" << values[(values.size() * p - 1) / 100];
            out << ",\"max\":" << values.back() << '}';
        }
        out << "}}\n";
        if (!out.flush())
            std::cerr << "Failed to write ASTERBOUND_TRACE: " << path << '\n';
    }
};
auto const tracePath = [] {
    auto path = std::getenv("ASTERBOUND_TRACE");
    return path ? std::string(path) : std::string{};
}();
}  // namespace

bool const enabled = !tracePath.empty();
void record(Event event) {
    if (!enabled)
        return;
    static Recorder recorder{tracePath, {}, {}, 0};
    thread_local auto slot = recorder.attach();
    if (slot)
        slot->get().push(event);
}
}  // namespace Star::Performance
