module;
import std;
import star.execution;
import star.format;
import star.resource_graph;
import star.task;

namespace Star {
struct ContentBuildContext;

// Blocked: a prerequisite failed. Stopped: cancelled at admission or in the
// queue. Skipped: never submitted because the graph was stopped.
enum class ResourceLoadStatus : std::uint8_t {
    Unrequested,
    Skipped,
    Stopped,
    Blocked,
    Failed,
    Loaded
};

struct ResourceLoadRecord {
    ResourceLoadStatus status = ResourceLoadStatus::Skipped;
    // Offset from graph start to readiness, delay before invocation, then time
    // in the load (including a possible wait on another caller's slot).
    std::chrono::nanoseconds ready{};
    std::chrono::nanoseconds wait{};
    std::chrono::nanoseconds build{};
    ResourceMask blockedBy = 0;  // Direct failed or blocked prerequisites.
    std::optional<StarException> failure;
};

struct ResourceLoadReport {
    std::array<ResourceLoadRecord, RESOURCE_COUNT> records{};
    std::chrono::nanoseconds elapsed{};
    // Longest chain of actual builds, excluding queue delays. Read the set
    // bits in RESOURCE_ORDER to walk it from prerequisite to consumer.
    ResourceMask criticalPath = 0;
    std::chrono::nanoseconds criticalBuild{};

    ResourceLoadRecord const& operator[](ResourceKey key) const& noexcept {
        return records[resource_index(key)];
    }
    ResourceLoadRecord const& operator[](ResourceKey) const&& = delete;
};

// Own the generation through all completions. The caller owns the report and
// joins only after the terminal signal: each completion may admit more work.
Task<void> load_resources(ExecutionScope const& scope, ContentBuildContext context,
                          ResourceLoadReport& report);
}  // namespace Star

export module star.resource_loader;
export namespace Star {
using ::Star::ResourceLoadStatus;
using ::Star::ResourceLoadRecord;
using ::Star::ResourceLoadReport;
using ::Star::load_resources;
}  // namespace Star
