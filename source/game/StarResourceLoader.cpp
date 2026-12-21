import std;
import star.content_runtime;
import star.execution;
import star.format;
import star.resource_graph;
import star.resource_loader;
import star.task;
import star.unique_function;

namespace Star {
namespace {
using Clock = std::chrono::steady_clock;
using Nanoseconds = std::chrono::nanoseconds;

ResourceMask initial(ResourceMask requested) {
    ResourceMask ready = 0;
    for (auto const& descriptor : RESOURCE_DESCRIPTORS)
        if (!(descriptor.dependencies & requested))
            ready |= resource_bit(descriptor.key);
    return ready & requested;
}

// Only the final arrival reads other nodes' records. Select errors in plan
// order, independent of both worker completion and dynamic submission order.
TaskResult<void> summarize(ResourceLoadReport& report) {
    struct Path {
        ResourceMask keys = 0;
        Nanoseconds build{};
    };
    std::array<Path, RESOURCE_COUNT> paths{};
    ResourceMask failed = 0;
    TaskResult<void> result;
    bool cancelled = false;
    for (auto key : RESOURCE_ORDER) {
        auto index = resource_index(key);
        auto& record = report.records[index];
        auto dependencies = RESOURCE_DESCRIPTORS[index].dependencies;
        if (record.status == ResourceLoadStatus::Unrequested)
            continue;
        if (record.status == ResourceLoadStatus::Skipped) {
            record.blockedBy = dependencies & failed;
            if (record.blockedBy) {
                record.status = ResourceLoadStatus::Blocked;
                failed |= resource_bit(key);
            } else {
                cancelled = true;
            }
            continue;
        }
        if (record.status == ResourceLoadStatus::Stopped) {
            cancelled = true;
            continue;
        }
        if (record.failure) {
            if (result)
                result = std::unexpected(*record.failure);
            failed |= resource_bit(key);
        }

        auto& path = paths[index];
        for (; dependencies; dependencies &= dependencies - 1) {
            auto const& prefix = paths[std::countr_zero(dependencies)];
            if (!path.keys || prefix.build > path.build)
                path = prefix;
        }
        path.keys |= resource_bit(key);
        path.build += record.build;
        if (!report.criticalPath || path.build > report.criticalBuild) {
            report.criticalPath = path.keys;
            report.criticalBuild = path.build;
        }
    }
    if (cancelled && result)
        return std::unexpected(TaskStopped{});
    return result;
}

class Load final : public std::enable_shared_from_this<Load> {
public:
    Load(ExecutionScope const& scope, ContentBuildContext context, ResourceLoadReport& report)
        : target_(scope.submission()),
          stop_(scope.stop_token()),
          context_(std::move(context)),
          report_(report),
          loaded_(ALL_RESOURCES & ~context_.requested),
          pending_(initial(context_.requested)) {}

    void start(TaskReceiver<void> receiver, std::stop_token inherited) {
        inherited_ = std::move(inherited);
        receiver_ = std::move(receiver);
        report_ = {};
        started_ = Clock::now();
        for (auto key : RESOURCE_ORDER)
            if (!(context_.requested & resource_bit(key)))
                report_.records[resource_index(key)].status = ResourceLoadStatus::Unrequested;
        if (!pending_) {
            (void)receiver_(TaskResult<void>{});
            return;
        }
        dispatch_(pending_, {});
    }
private:
    Nanoseconds elapsed_() const {
        return std::chrono::duration_cast<Nanoseconds>(Clock::now() - started_);
    }

    // Admission can reject synchronously, even from a completion callback. The
    // whole batch is reserved under the lock, but submission never holds it.
    void dispatch_(ResourceMask ready, Nanoseconds readyAt) {
        auto self = shared_from_this();
        for (; ready; ready &= ready - 1) {
            auto index = std::countr_zero(ready);
            auto key = RESOURCE_DESCRIPTORS[index].key;
            auto& record = report_.records[index];
            record.ready = readyAt;
            record.wait = elapsed_() - readyAt;
            target_.submit(
                [&snapshot = context_.snapshot, key](std::stop_token) -> ExecutionResult {
                    auto loaded = snapshot.load(key);
                    if (!loaded)
                        return std::unexpected(
                            std::move(loaded.error())
                                .with_context(
                                    Star::format("While loading resource {}",
                                                 RESOURCE_DESCRIPTORS[resource_index(key)].name)));
                    return ExecutionStatus::Succeeded;
                },
                [self, key](ExecutionTrace const& trace, ExecutionResult const& result) {
                    self->complete_(key, trace, result);
                },
                inherited_);
        }
    }

    void complete_(ResourceKey key, ExecutionTrace const& trace, ExecutionResult const& result) {
        auto index = resource_index(key);
        auto& record = report_.records[index];
        record.wait += trace.queued;
        if (!result) {
            record.status = ResourceLoadStatus::Failed;
            record.failure = result.error();
            record.build = trace.elapsed;
        } else if (*result == ExecutionStatus::Stopped) {
            record.status = ResourceLoadStatus::Stopped;
        } else {
            record.status = ResourceLoadStatus::Loaded;
            record.build = trace.elapsed;
        }

        if (context_.completed)
            context_.completed->get().fetch_or(resource_bit(key), std::memory_order_relaxed);
        ResourceMask ready = 0;
        bool last;
        {
            std::lock_guard lock(mutex_);
            // Only the final successful prerequisite can release a consumer.
            // Failed nodes never enter loaded_; independent branches continue.
            if (record.status == ResourceLoadStatus::Loaded && !stop_.stop_requested() &&
                !inherited_.stop_requested()) {
                loaded_ |= resource_bit(key);
                for (auto next = RESOURCE_CONSUMERS[index] & context_.requested; next;
                     next &= next - 1) {
                    auto const& consumer = RESOURCE_DESCRIPTORS[std::countr_zero(next)];
                    if (!(consumer.dependencies & ~loaded_))
                        ready |= resource_bit(consumer.key);
                }
            }
            pending_ = (pending_ & ~resource_bit(key)) | ready;
            last = !pending_;
        }
        if (last) {
            report_.elapsed = elapsed_();
            (void)receiver_(summarize(report_));
        } else if (ready) {
            dispatch_(ready, elapsed_());
        }
    }

    ExecutionScope::Submission target_;
    std::stop_token stop_;
    std::stop_token inherited_;
    ContentBuildContext context_;
    ResourceLoadReport& report_;
    TaskReceiver<void> receiver_;
    Clock::time_point started_;
    std::mutex mutex_;
    ResourceMask loaded_;
    ResourceMask pending_;
};
}  // namespace

Task<void> load_resources(ExecutionScope const& scope, ContentBuildContext context,
                          ResourceLoadReport& report) {
    return Task<void>::defer(
        [load = std::make_shared<Load>(scope, std::move(context),
                                       report)](TaskReceiver<void> receiver, std::stop_token stop) {
            load->start(std::move(receiver), std::move(stop));
        });
}
}  // namespace Star
