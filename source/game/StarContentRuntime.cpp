import std;
import star.content_runtime;
import star.root;
import star.assets;
import star.asset_graph;
import star.asset_changes;
import star.asset_dependencies;
import star.asset_source;
import star.resource_budget;
import star.directory_watch;
import star.file;
import star.resource_graph;
import star.resource_loader;
import star.execution;
import star.task;
import star.listener;
import star.algorithm;
import star.set;
import star.map;
import star.configuration;
import star.json;
import star.format;
import star.string;
import star.list;
import star.logging;
import star.encode;
import star.random;
import star.monster_database;
import star.npc_database;
import star.dungeon_generator;
import star.player_factory;
import star.entity_factory;
import star.stored_functions;
import star.treasure;
import star.name_generator;
import star.terrain_database;
import star.liquids_database;
import star.vehicle_database;
import star.tileset_database;
import star.species_database;
import star.projectile_database;
import star.ai_database;
import star.behavior_database;
import star.dance_database;
import star.tech_database;
import star.codex_database;
import star.collection_database;
import star.stagehand_database;
import star.emote_processor;
import star.damage_database;
import star.effect_source_database;
import star.particle_database;
import star.radio_message_database;
import star.status_effect_database;
import star.quest_template_database;
import star.spawn_type_database;
import star.tenant_database;
import star.statistics_database;
import star.versioning_database;
import star.item_database;
import star.material_database;
import star.biome_database;
import star.image_metadata_database;
import star.object_database;
import star.plant_database;

namespace Star {

namespace {

// The journal is shared only by successive generations of the same source set.
// Sampling is not consumption: a rejected transaction must not lose edits, and
// events observed during validation must survive publication.
class SourceJournal {
public:
    explicit SourceJournal(StringList roots) : roots_(std::move(roots)) {
        arm_();
    }

    bool watching() const {
        std::lock_guard lock(mutex_);
        return watch_ != nullptr;
    }

    bool poll() {
        std::lock_guard lock(mutex_);
        collect_();
        if (!notify_ || Clock::now() < quietUntil_)
            return false;
        notify_ = false;
        return true;
    }

    std::optional<StringList> sample(std::uint64_t& ticket, bool incremental) {
        std::lock_guard lock(mutex_);
        collect_();
        ticket = revision_;
        notify_ = false;
        if (!incremental || !watch_ || rescan_ || files_.empty())
            return {};
        StringList paths;
        paths.reserve(files_.size());
        for (auto const& file : files_)
            paths.push_back(file);
        return paths;
    }

    void detach() {
        std::lock_guard lock(mutex_);
        watch_.reset();
        missing_.clear();
        files_.clear();
        notify_ = false;
    }

    void acknowledge(std::uint64_t ticket) {
        std::lock_guard lock(mutex_);
        if (ticket != revision_)
            return;
        files_.clear();
        rescan_ = false;
        notify_ = false;
    }
private:
    using Clock = std::chrono::steady_clock;

    void arm_() {
        watch_.reset();
        missing_.clear();
        StringList paths;
        for (auto const& root : roots_) {
            auto path = absolute_asset_path(root);
            if (!path)
                return;
            auto exists = File::exists(*path);
            if (!exists)
                return;
            if (*exists)
                paths.push_back(std::move(*path));
            else
                missing_.push_back(std::move(*path));
        }
        if (!paths.empty()) {
            auto created = DirectoryWatch::create(paths);
            if (created)
                watch_ = std::move(*created);
        }
    }

    void collect_() {
        bool reset = std::ranges::any_of(missing_, [](String const& path) {
            return File::exists(path).value_or(false);
        });
        if (!reset && watch_) {
            auto edits = watch_->collect();
            reset = !edits || edits->rescan;
            if (!reset) {
                if (edits->files.empty())
                    return;
                for (auto& file : edits->files)
                    files_.emplace(std::move(file).utf8());
                reset = files_.size() > 8192;
            }
        } else if (!reset) {
            return;
        }
        if (reset) {
            // Rearm before rediscovery so writes racing a full scan aren't lost.
            files_.clear();
            rescan_ = true;
            arm_();
        }
        ++revision_;
        notify_ = true;
        quietUntil_ = Clock::now() + std::chrono::milliseconds(100);
    }

    StringList roots_;
    StringList missing_;
    std::unique_ptr<DirectoryWatch> watch_;
    std::unordered_set<std::string> files_;
    mutable std::mutex mutex_;
    std::uint64_t revision_ = 0;
    Clock::time_point quietUntil_;
    bool rescan_ = false;
    bool notify_ = false;
};

}  // namespace

struct ContentRuntime::Catalogs {
    using Storage = decltype(RESOURCE_REGISTRY)::Storage<ResourceSlot>;
    Storage slots;
    ResourceSlot<Configuration> config;
    ResourceSlot<Assets> assets;
    std::shared_ptr<SourceJournal> journal;
    StringList directories;
    std::unordered_map<std::string, String> provisionalIds;
    ResourceMask loaded = 0;
    template <typename T>
    ResourceSlot<T>& slot() {
        return std::get<ResourceSlot<T>>(slots);
    }

    struct Record {
        std::weak_ptr<void const> owner;
        std::uint64_t serial = 0;
        std::size_t producing = 0;
        AssetReads queries;
    };
    std::mutex indexMutex;
    std::uint64_t serial = 0;
    std::array<Record, RESOURCE_COUNT> records;
    std::array<ResourceMask, RESOURCE_COUNT> consumers = RESOURCE_CONSUMERS;
    CaseInsensitiveStringMap<ResourceMask> readers;

    // Requires indexMutex. Transfer paths to the reverse index; retain only
    // scan predicates and source-list reads on the forward side.
    void record(ResourceKey key, AssetReads& reads, ResourceMask dependencies) {
        auto bit = resource_bit(key);
        for (auto const& path : reads.paths) {
            auto normalized = CaseInsensitiveStringView::create(path);
            if (!normalized)
                continue;  // Invalid UTF-8 cannot occur in a published file index.
            if (auto found = readers.find(*normalized); found != readers.end())
                found->second |= bit;
            else
                readers[*CaseInsensitiveString::create(path)] = bit;
        }
        reads.paths.clear();
        records[resource_index(key)].queries.merge(reads);
        for (; dependencies; dependencies &= dependencies - 1)
            consumers[std::countr_zero(dependencies)] |= bit;
    }

    ResourceMask affected(AssetChanges const& changes, ReloadAnalysis& analysis) const {
        ResourceMask changed = 0;
        for (auto const& key : changes.paths)
            if (auto entry = readers.find(key); entry != readers.end())
                changed |= entry->second;
        for (auto key : RESOURCE_ORDER) {
            auto const& entry = records[resource_index(key)];
            if (!entry.serial || (changed & resource_bit(key)))
                continue;
            // A pending cache fill hasn't committed its read set yet. Retire
            // its owner rather than waiting while holding all catalog locks.
            if (entry.producing || (changes.sources && entry.queries.sources) ||
                std::ranges::any_of(changes.membership, [&](String const& path) {
                    return entry.queries.matches_scan(path);
                }))
                changed |= resource_bit(key);
        }
        analysis.direct = changed;
        analysis.affected = affected_resources(changed, consumers);
        return analysis.affected;
    }

    // Caches populated by lazy Root callbacks, Lua state, and stored provider
    // references cannot be shared between generations. Plain value catalogs can.
    ResourceMask inherit(Catalogs const& previous, ResourceMask affected) {
        using K = ResourceKey;
        constexpr auto LOCAL =
            resource_bit(K::ObjectDatabase) | resource_bit(K::ItemDatabase) |
            resource_bit(K::MonsterDatabase) | resource_bit(K::NpcDatabase) |
            resource_bit(K::EntityFactory) | resource_bit(K::VersioningDatabase) |
            resource_bit(K::SpeciesDatabase) | resource_bit(K::ImageMetadataDatabase) |
            resource_bit(K::TilesetDatabase) | resource_bit(K::DungeonDefinitions) |
            resource_bit(K::CollectionDatabase) | resource_bit(K::TenantDatabase) |
            resource_bit(K::StatisticsDatabase) | resource_bit(K::BehaviorDatabase) |
            resource_bit(K::BiomeDatabase);
        auto reused = previous.loaded & ~(affected | affected_resources(LOCAL, previous.consumers));
        if (!reused)
            return 0;
        auto copy = [&]<typename T>(ResourceSlot<T>& slot) {
            constexpr auto KEY = RESOURCE_KEY<T>;
            constexpr auto INDEX = resource_index(KEY);
            if (reused & resource_bit(KEY)) {
                slot.value = std::get<ResourceSlot<T>>(previous.slots).value;
                records[INDEX] = previous.records[INDEX];
            }
        };
        std::apply([&](auto&... slot) { (copy(slot), ...); }, slots);
        serial = previous.serial;
        for (auto const& [key, mask] : previous.readers)
            if (auto inherited = mask & reused)
                readers.emplace(key, inherited);
        for (std::size_t i = 0; i < RESOURCE_COUNT; ++i)
            consumers[i] |= previous.consumers[i] & reused;
        return loaded = reused;
    }

    void retire() {
        // No slot is reachable by a producer once the generation retires.
        std::array<std::shared_ptr<void const>, RESOURCE_COUNT> retired;
        auto detach = [&]<typename T>(ResourceSlot<T>& slot) {
            constexpr auto KEY = RESOURCE_KEY<T>;
            retired[RESOURCE_PLAN.rank[resource_index(KEY)]] = std::move(slot.value);
        };
        std::apply([&](auto&... slot) { (detach(slot), ...); }, slots);
    }
    ~Catalogs() {
        retire();
    }
};

class ContentGeneration final {
public:
    explicit ContentGeneration(std::uint64_t id) : publication(id), validating(id != 0) {}
    std::uint64_t const publication;
    std::atomic<bool> validating;
    // Slot values memoize a fixed source set and never change once built.
    mutable ContentRuntime::Catalogs catalogs;
};

thread_local ContentBinding::Link ContentBinding::gCurrent;

ContentBinding::ContentBinding(ContentSnapshot snapshot)
    : owned_(std::move(snapshot)),
      view_(*owned_),
      previous_(std::exchange(gCurrent, std::cref(*this))) {}

ContentBinding::ContentBinding(std::reference_wrapper<ContentSnapshot const> inherited)
    : view_(inherited),
      previous_(std::exchange(gCurrent, std::cref(*this))) {}

ContentBinding::~ContentBinding() {
    gCurrent = previous_;
}

ContentBinding::Link ContentBinding::find_(ContentRuntime const& runtime) noexcept {
    for (auto entry = gCurrent; entry; entry = entry->get().previous_)
        if (std::addressof(entry->get().view_.get().runtime_.get()) == std::addressof(runtime))
            return entry;
    return {};
}

ContentBinding ContentSnapshot::bind() const {
    return ContentBinding(*this);
}

std::uint64_t ContentSnapshot::publication() const noexcept {
    return generation_->publication;
}

std::expected<void, StarException> ContentSnapshot::load(ResourceKey key) const {
    auto binding = bind();
    return runtime_.get().load(key);
}

std::shared_ptr<ContentGeneration const> ContentRuntime::current_() const noexcept {
    std::lock_guard lock(publicationMutex_);
    return published_;
}

ContentSnapshot ContentRuntime::capture() {
    if (auto binding = ContentBinding::find_(*this))
        return binding->get().view_.get();
    return ContentSnapshot(*this, current_());
}

ContentBinding ContentRuntime::pin() {
    if (auto binding = ContentBinding::find_(*this))
        return ContentBinding(binding->get().view_);
    return ContentBinding(ContentSnapshot(*this, current_()));
}

std::uint64_t ContentRuntime::publication() const noexcept {
    if (auto binding = ContentBinding::find_(*this))
        return binding->get().view_.get().publication();
    return current_()->publication;
}

bool ContentRuntime::validating() const noexcept {
    auto binding = ContentBinding::find_(*this);
    return binding &&
           binding->get().view_.get().generation_->validating.load(std::memory_order_acquire);
}

ContentRuntime::Catalogs& ContentRuntime::catalogs_() const {
    return ContentBinding::find_(*this)->get().view_.get().generation_->catalogs;
}

std::unordered_map<std::string, String>& ContentRuntime::provisional_ids_() {
    return catalogs_().provisionalIds;
}

auto ContentRuntime::configuration_slot_() -> ResourceSlot<Configuration>& {
    return catalogs_().config;
}

thread_local std::optional<std::reference_wrapper<ContentRuntime::Observation>>
    ContentRuntime::Observation::gCurrent;

ContentRuntime::Observation::Observation(ContentRuntime& runtime, ResourceKey key)
    : runtime_(runtime),
      binding_(runtime.pin()),
      key_(key),
      previous_(std::exchange(gCurrent, std::ref(*this))) {}

ContentRuntime::Observation::Observation(
    ContentRuntime& runtime, ResourceKey key,
    std::function<bool(std::shared_ptr<void const> const&)> const& matches)
    : Observation(runtime, key) {
    building_ = false;
    auto& catalogs = runtime_.catalogs_();
    std::lock_guard lock(catalogs.indexMutex);
    auto& entry = catalogs.records[resource_index(key)];
    if (matches(entry.owner.lock())) {
        serial_ = entry.serial;
        ++entry.producing;
    }
}

ContentRuntime::Observation::~Observation() {
    gCurrent = previous_;
    if (!serial_)
        return;
    auto& catalogs = runtime_.catalogs_();
    std::lock_guard lock(catalogs.indexMutex);
    auto& entry = catalogs.records[resource_index(key_)];
    if (entry.serial == serial_) {
        --entry.producing;
        catalogs.record(key_, reads_, dependencies_);
    }
}

void ContentRuntime::publish_(Observation& build, std::shared_ptr<void const> const& owner) {
    std::lock_guard lock(catalogs_().indexMutex);
    auto& entry = catalogs_().records[resource_index(build.key_)];
    entry.owner = owner;
    catalogs_().loaded |= resource_bit(build.key_);
    entry.serial = ++catalogs_().serial;
    catalogs_().record(build.key_, build.reads_, build.dependencies_);
}

std::expected<void, StarException> ContentRuntime::enter_(ResourceKey key) {
    auto current = Observation::gCurrent;
    if (!current)
        return {};
    if (std::addressof(current->get().runtime_) == this)
        current->get().dependencies_ |= resource_bit(key);
    // A lazy read can be nested under another factory. Check the actual
    // outer slot before blocking, not just the innermost cache observer.
    for (; current; current = current->get().previous_) {
        auto const& parent = current->get();
        if (!parent.building_ || std::addressof(parent.runtime_) != this)
            continue;
        auto from = resource_index(parent.key_);
        auto to = resource_index(key);
        if (RESOURCE_PLAN.rank[to] >= RESOURCE_PLAN.rank[from])
            return std::unexpected(
                StarException::format("Resource dependency cycle or lock inversion: {} -> {}",
                                      RESOURCE_DESCRIPTORS[from].name,
                                      RESOURCE_DESCRIPTORS[to].name));
        break;
    }
    return {};
}

std::expected<void, StarException> ContentRuntime::load(ResourceKey key) {
    auto binding = pin();
    auto run = [this]<typename T>(ResourceSlot<T>&) {
        if constexpr (std::same_as<T, Configuration>)
            return root_.configuration().transform([](auto const&) {});
        else
            return get<T>().transform([](auto const&) {});
    };
    if (key == ResourceKey::Configuration)
        return run(catalogs_().config);
    if (key == ResourceKey::Assets)
        return run(catalogs_().assets);
    std::expected<void, StarException> loaded;
    auto visit = [&]<typename T>(ResourceSlot<T>& slot) {
        if (key != RESOURCE_KEY<T>)
            return false;
        loaded = run(slot);
        return true;
    };
    if (!std::apply([&](auto&... slot) { return (visit(slot) || ...); }, catalogs_().slots))
        return std::unexpected(StarException("Unknown resource key"));
    return loaded;
}

// One background coordinator, separate from the graph workers it drains.
// Cold tasks hold a weak queue, never a borrowed Root.
struct ContentRuntime::ReloadQueue {
    explicit ReloadQueue(ContentRuntime& content) : content(content) {}
    using Clock = std::chrono::steady_clock;
    using Receivers = std::vector<TaskReceiver<ReloadResult>>;
    ContentRuntime& content;
    ExecutionRuntime workers{"Content validation", 4};
    std::optional<ExecutionScope> dispatch;
    std::optional<ExecutionScope> retirements;
    struct Resident {
        std::uint64_t publication;
        std::weak_ptr<Assets const> assets;
    };
    std::vector<Resident> live;
    // A graph, standalone Assets owner or snapshot can release the last lease.
    // Keep DB/Lua teardown in catalog order; only move the self-contained asset
    // store (including its worker joins) off the releasing thread.
    struct Lease {
        std::weak_ptr<ReloadQueue> queue;
        std::shared_ptr<Assets> assets;
        ~Lease() {
            if (auto owner = queue.lock())
                owner->retire(std::move(assets));
        }
    };

    void retire(std::shared_ptr<Assets> assets) {
        std::unique_lock lock(mutex);
        if (closing)
            return;
        if (!retirements) {
            auto scheduler = workers.scheduler(ExecutionDomain::Io);
            if (!scheduler)
                return;
            retirements.emplace(*scheduler);
        }
        // Do not turn a reload storm into an unbounded queue of frozen stores.
        if (retirements->stats().pending >= 2)
            return;
        auto target = retirements->submission();
        lock.unlock();
        target.submit([assets = std::move(assets)](std::stop_token) mutable -> ExecutionResult {
            assets.reset();
            return ExecutionStatus::Succeeded;
        });
    }
    std::recursive_mutex builder;
    StringList staged;
    std::uint64_t nextId = 0;

    std::mutex mutex;
    bool closing = false;
    bool draining = false;
    bool asynchronous = false;
    std::optional<std::stop_source> active;
    std::uint64_t revision = 0;
    std::optional<StringList> paths;
    Receivers receivers;
    ReloadProgress progress;
    Clock::time_point started;
    std::atomic<ResourceMask> completed{0};

    void admit(std::optional<StringList> edits, TaskReceiver<ReloadResult> receiver);
    void drain();
    void stop(bool close);
    static void deliver(Receivers batch, TaskResult<ReloadResult> const& result) {
        for (auto& receiver : batch)
            (void)receiver(result);
    }
};

class ContentTransaction final {
    using Queue = ContentRuntime::ReloadQueue;
    using Clock = Queue::Clock;
    using Catalogs = ContentRuntime::Catalogs;
public:
    explicit ContentTransaction(Queue& queue, std::optional<std::uint64_t> request = {})
        : queue_(queue),
          content_(queue.content),
          root_(content_.root_),
          request_(request),
          original_(content_, content_.current_()),
          next_(std::make_shared<ContentGeneration>(++queue.nextId)),
          candidate_(content_, next_) {}

    Queue::Receivers completed;
    TaskResult<ReloadResult> run(std::optional<StringList> directories,
                                 std::optional<StringList> const& paths, bool config) {
        {
            std::lock_guard lock(queue_.mutex);
            if (queue_.closing || (request_ && *request_ != queue_.revision))
                return std::unexpected(TaskStopped{});
            queue_.asynchronous = request_.has_value();
            stop_ = queue_.active.emplace().get_token();
            queue_.started = Clock::now();
            queue_.completed = 0;
            queue_.progress = {};
            queue_.progress.phase = ReloadPhase::Discovering;
            queue_.progress.candidate = next_->publication;
        }
        auto current = original_.bind();
        auto result = prepare_(std::move(directories), paths, config);
        if (!result) {
            // Lua destructors must also see the rejected generation.
            auto binding = candidate_.bind();
            next_->catalogs.retire();
            std::lock_guard lock(queue_.mutex);
            finish_();
            queue_.progress.elapsed = Clock::now() - queue_.started;
            queue_.progress.report = report_;
            queue_.progress.analysis = analysis_;
            if (stop_.stop_requested() || std::holds_alternative<TaskStopped>(result.error())) {
                queue_.progress.phase = ReloadPhase::Cancelled;
                return std::unexpected(TaskStopped{});
            }
            queue_.progress.phase = ReloadPhase::Failed;
            queue_.progress.failure = std::get<StarException>(result.error());
            return result;
        }
        if (obsoleteJournal_)
            obsoleteJournal_->detach();
        auto committed = candidate_.bind();
        if (auto notified = root_.reloadListeners_.trigger(); !notified)
            result->notificationError = std::move(notified.error());
        return result;
    }
private:
    TaskResult<ReloadResult> prepare_(std::optional<StringList> directories,
                                      std::optional<StringList> const& paths, bool config) {
        auto& previous = original_.generation_->catalogs;
        auto& next = next_->catalogs;
        next.directories = directories ? *directories : queue_.staged;
        auto previousAssets = previous.assets.snapshot();
        auto previousConfig = previous.config.snapshot();
        std::optional<std::uint64_t> revision;
        if (previousConfig) {
            auto saved = previousConfig->snapshot();
            revision = saved.revision;
            if (config) {
                std::lock_guard lock(root_.configurationMutex_);
                if (auto written = root_.write_config_(); !written)
                    return std::unexpected(std::move(written.error()));
            } else {
                next.config.value =
                    std::make_shared<Configuration>(root_.settings_.defaultConfiguration,
                                                    std::move(saved.value));
            }
        }
        auto binding = candidate_.bind();
        if (previousConfig) {
            auto loaded = root_.configuration();
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
        }
        // Configuration-only roots do not require a preload.config.
        if (previousAssets || paths || directories || !config ||
            !root_.settings_.assetSources.empty() || !root_.settings_.assetDirectories.empty() ||
            !next.directories.empty()) {
            auto allowed = content_.allow_remote_();
            if (!allowed)
                return std::unexpected(std::move(allowed.error()));
            auto started = Clock::now();
            std::optional<StringList> dirty;
            if (previousAssets && previous.directories != next.directories)
                obsoleteJournal_ = previous.journal;
            if (previousAssets && previous.directories == next.directories) {
                next.journal = previous.journal;
                if (next.journal)
                    dirty = next.journal->sample(ticket_, paths && paths->empty() &&
                                                              root_.settings_.assetsSettings
                                                                  .incrementalDiscovery);
            }
            analysis_->incremental = dirty.has_value();
            // Candidate is still private: no graph workers or validators yet.
            auto assets = next.assets.load_locked(content_.logger_, 0, [&] {
                return content_.discover_(next, *allowed, previousAssets, std::move(dirty));
            });
            analysis_->discovery = Clock::now() - started;
            if (!assets)
                return std::unexpected(std::move(assets.error()));
            analysis_->index = (*assets)->index_stats();
            if (stop_.stop_requested())
                return std::unexpected(TaskStopped{});
            if (previousAssets || paths) {
                started = Clock::now();
                StringList const noEdits;
                auto changes = AssetChanges::between(previousAssets ? *previousAssets : **assets,
                                                     **assets, paths ? *paths : noEdits);
                if (!changes)
                    return std::unexpected(std::move(changes.error()));
                analysis_->changedPaths = changes->paths.size();
                analysis_->permissions = changes->permissions;
                analysis_->sources = changes->sources;
                for (auto const& path : changes->paths | std::views::take(16))
                    analysis_->examples.push_back(path.string());
                if (previousAssets) {
                    if (!changes->permissions)
                        analysis_->inherited = (*assets)->inherit_cache(*previousAssets, *changes);
                    std::lock_guard index(previous.indexMutex);
                    auto affected = previous.affected(*changes, *analysis_);
                    if (paths && !changes->permissions)
                        reused_ = next.inherit(previous, affected);
                }
                analysis_->comparison = Clock::now() - started;
            }
        }

        for (;;) {
            ResourceMask missing;
            {
                std::lock_guard index(previous.indexMutex);
                missing = previous.loaded & ~next.loaded;
            }
            if (missing) {
                auto built = build_(missing);
                if (!built)
                    return std::unexpected(std::move(built.error()));
            }
            if (stop_.stop_requested())
                return std::unexpected(TaskStopped{});
            {
                std::lock_guard lock(queue_.mutex);
                queue_.progress.phase = ReloadPhase::Validating;
            }
            if (auto checked = root_.validators_.trigger(); !checked)
                return std::unexpected(std::move(checked.error()));

            // A catalog can have finished its first lazy load while the candidate
            // was building. Validate that catalog too before swapping the owner.
            std::lock_guard configLock(root_.configurationMutex_);
            std::lock_guard index(previous.indexMutex);
            if (previous.loaded & ~next.loaded)
                continue;
            std::lock_guard lock(queue_.mutex);
            if (stop_.stop_requested())
                return std::unexpected(TaskStopped{});
            if (revision && previousConfig->snapshot().revision != *revision)
                return std::unexpected(
                    StarException("Configuration changed during content reload"));
            std::unique_lock storage(root_.modStorageMutex_, std::defer_lock);
            if (!next.provisionalIds.empty()) {
                storage.lock();
                for (auto const& [path, name] : next.provisionalIds)
                    if (root_.modStorageIds_.contains(path) ||
                        root_.modStorageUsedIds_.contains(name.utf8()))
                        return std::unexpected(
                            StarException("Mod storage identities changed during reload"));
                for (auto const& entry : next.provisionalIds)
                    root_.modStorageUsedIds_.insert(entry.second.utf8());
                // Node transfer preserves all outstanding name references.
                root_.modStorageIds_.merge(next.provisionalIds);
            }
            if (!config && previousConfig)
                next.config.value = previousConfig;
            if (config)
                root_.savedConfigRevision_.reset();
            if (directories)
                queue_.staged = std::move(*directories);
            if (next.journal)
                next.journal->acknowledge(ticket_);
            analysis_->rebuilt = next.loaded & ~reused_;
            analysis_->reused = reused_;
            next_->validating.store(false, std::memory_order_release);
            {
                std::lock_guard publication(content_.publicationMutex_);
                content_.published_ = next_;
            }
            finish_();
            queue_.progress.phase = ReloadPhase::Published;
            queue_.progress.elapsed = Clock::now() - queue_.started;
            queue_.progress.report = report_;
            queue_.progress.analysis = analysis_;
            return ReloadResult{.publication = next_->publication,
                                .rebuilt = next.loaded & ~reused_,
                                .reused = reused_,
                                .elapsed = queue_.progress.elapsed,
                                .report = report_,
                                .analysis = analysis_,
                                .notificationError = {}};
        }
    }

    TaskResult<void> build_(ResourceMask missing) {
        if (stop_.stop_requested())
            return std::unexpected(TaskStopped{});
        auto scheduler = queue_.workers.scheduler();
        if (!scheduler)
            return std::unexpected(std::move(scheduler.error()));
        ExecutionScope scope(*scheduler);
        std::stop_callback cancel(stop_, [&] { scope.request_stop(); });
        {
            std::lock_guard lock(queue_.mutex);
            queue_.progress.phase = ReloadPhase::Building;
            queue_.progress.requested |= missing;
        }
        auto pass = std::make_shared<ResourceLoadReport>();
        TaskFuture result(
            load_resources(scope, {candidate_, missing, std::ref(queue_.completed)}, *pass));
        auto loaded = result.get();
        auto joined = scope.join();
        if (!report_) {
            report_ = std::move(pass);
        } else {
            for (auto keys = missing; keys; keys &= keys - 1) {
                auto i = std::countr_zero(keys);
                report_->records[i] = std::move(pass->records[i]);
            }
            report_->elapsed += pass->elapsed;
            if (pass->criticalBuild > report_->criticalBuild) {
                report_->criticalPath = pass->criticalPath;
                report_->criticalBuild = pass->criticalBuild;
            }
        }
        if (stop_.stop_requested())
            return std::unexpected(TaskStopped{});
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        if (!joined)
            return std::unexpected(std::move(joined.error()));
        return {};
    }

    // Transfer waiters at the linearization point, before running observers.
    // A request racing notification belongs to the following transaction.
    void finish_() {
        queue_.active.reset();
        if (request_ && *request_ == queue_.revision) {
            completed.swap(queue_.receivers);
            queue_.paths.reset();
        }
    }

    Queue& queue_;
    ContentRuntime& content_;
    Root& root_;
    std::optional<std::uint64_t> request_;
    ContentSnapshot original_;
    std::shared_ptr<ContentGeneration> next_;
    ContentSnapshot candidate_;
    std::stop_token stop_;
    ResourceMask reused_ = 0;
    std::uint64_t ticket_ = 0;
    std::shared_ptr<SourceJournal> obsoleteJournal_;
    std::shared_ptr<ReloadAnalysis> analysis_ = std::make_shared<ReloadAnalysis>();
    std::shared_ptr<ResourceLoadReport> report_;
};

void ContentRuntime::ReloadQueue::admit(std::optional<StringList> edits,
                                        TaskReceiver<ReloadResult> receiver) {
    std::unique_lock lock(mutex);
    if (closing) {
        lock.unlock();
        (void)receiver(std::unexpected(TaskStopped{}));
        return;
    }
    if (!dispatch) {
        auto scheduler = workers.scheduler(ExecutionDomain::Background);
        if (!scheduler) {
            lock.unlock();
            (void)receiver(std::unexpected(std::move(scheduler.error())));
            return;
        }
        dispatch.emplace(*scheduler);
    }
    if (receivers.empty() || !edits)
        paths = std::move(edits);
    else if (paths)
        paths->append_range(std::move(*edits));
    receivers.emplace_back(std::move(receiver));
    ++revision;
    if (active && asynchronous)
        active->request_stop();
    if (draining)
        return;
    draining = true;
    if (!active)
        progress.phase = ReloadPhase::Queued;
    auto target = dispatch->submission();
    lock.unlock();
    target.submit(
        [this](std::stop_token) -> ExecutionResult {
            drain();
            return ExecutionStatus::Succeeded;
        },
        [this](ExecutionTrace const&, ExecutionResult const& result) {
            if (!result || *result == ExecutionStatus::Stopped)
                stop(false);
        });
}

void ContentRuntime::ReloadQueue::drain() {
    for (;;) {
        Receivers batch;
        TaskResult<ReloadResult> result;
        {
            std::lock_guard gate(builder);
            std::optional<StringList> edits;
            std::uint64_t request;
            {
                std::lock_guard lock(mutex);
                if (receivers.empty()) {
                    draining = false;
                    return;
                }
                request = revision;
                edits = paths;
            }
            ContentTransaction transaction(*this, request);
            result = transaction.run({}, edits, !edits);
            batch.swap(transaction.completed);
        }
        deliver(std::move(batch), result);
    }
}

void ContentRuntime::ReloadQueue::stop(bool close) {
    Receivers cancelled;
    {
        std::lock_guard lock(mutex);
        closing |= close;
        if (active)
            active->request_stop();
        if (!receivers.empty()) {
            ++revision;
            cancelled.swap(receivers);
            paths.reset();
            progress.phase = ReloadPhase::Cancelled;
        }
    }
    deliver(std::move(cancelled), std::unexpected(TaskStopped{}));
}

ContentRuntime::ContentRuntime(Root& root)
    : root_(root),
      logger_(root.logger()),
      published_(std::make_shared<ContentGeneration>(0)),
      reloads_(std::make_shared<ReloadQueue>(*this)) {}

ContentRuntime::~ContentRuntime() {
    auto binding = pin();
    catalogs_().retire();
}

void ContentRuntime::shutdown_() {
    reloads_->stop(true);
    if (reloads_->dispatch)
        (void)reloads_->dispatch->join();
    if (reloads_->retirements)
        (void)reloads_->retirements->join();
    (void)reloads_->workers.finish();
}

void ContentRuntime::cancel_reload() {
    reloads_->stop(false);
}

Task<ReloadResult> ContentRuntime::reload_async_(std::optional<StringList> paths) {
    return Task<ReloadResult>::defer([queue = std::weak_ptr(reloads_), paths = std::move(paths)](
                                         TaskReceiver<ReloadResult> receiver) mutable {
        if (auto owner = queue.lock())
            owner->admit(std::move(paths), std::move(receiver));
        else
            (void)receiver(std::unexpected(TaskStopped{}));
    });
}

ReloadProgress ContentRuntime::reload_progress() const {
    std::lock_guard lock(reloads_->mutex);
    auto progress = reloads_->progress;
    progress.completed = reloads_->completed.load(std::memory_order_relaxed);
    if (reloads_->active)
        progress.elapsed = ReloadQueue::Clock::now() - reloads_->started;
    return progress;
}

void ContentRuntime::poll_changes_() {
    auto current = current_();
    auto& catalogs = current->catalogs;
    std::unique_lock lock(catalogs.assets.mutex, std::try_to_lock);
    if (!lock || !catalogs.assets.value || !catalogs.journal)
        return;
    auto journal = catalogs.journal;
    lock.unlock();
    if (journal->poll()) {
        // The generation may have changed during collection. Keep edits that
        // raced publication on the same journal, not those from a removed mod.
        auto latest = current_();
        if (latest != current) {
            std::lock_guard guard(latest->catalogs.assets.mutex);
            if (latest->catalogs.journal != journal)
                return;
        }
        reload_async_(StringList{}).start([this](TaskResult<ReloadResult> result) {
            if (!result) {
                if (auto error = std::get_if<StarException>(&result.error()))
                    (void)logger_.warn("Automatic content reload rejected: {}", error->what());
            } else if (result->notificationError) {
                (void)logger_.warn("Content reload listener failed: {}",
                                   result->notificationError->what());
            }
        });
    }
}

ContentDiagnostics ContentRuntime::diagnostics() const {
    auto current = current_();
    auto& catalogs = current->catalogs;
    ContentDiagnostics result;
    result.budget = root_.resource_budget();
    result.gpu = root_.resource_ledger()->usage();
    auto assets = catalogs.assets.snapshot();
    if (assets) {
        result.current.emplace(current->publication, assets->index_stats(), assets->cache_usage());
        result.watching = catalogs.journal && catalogs.journal->watching();
    }
    std::vector<ReloadQueue::Resident> live;
    {
        std::lock_guard lock(reloads_->mutex);
        live = reloads_->live;
        if (reloads_->retirements) {
            auto stats = reloads_->retirements->stats();
            result.pendingRetirements = stats.pending;
            result.retired = stats.succeeded;
        }
    }
    for (auto const& entry : live) {
        if (entry.publication >= current->publication)
            continue;
        if (auto previous = entry.assets.lock())
            result.retained.emplace_back(entry.publication, previous->index_stats(),
                                         previous->cache_usage(),
                                         assets ? assets->shared_raw_bytes(*previous) : 0);
    }
    return result;
}

void ContentRuntime::stage_(StringList directories) {
    std::lock_guard gate(reloads_->builder);
    reloads_->staged = directories;
    auto current = current_();
    auto& catalogs = current->catalogs;
    std::lock_guard lock(catalogs.assets.mutex);
    if (!catalogs.assets.value)
        catalogs.directories = std::move(directories);
}

std::expected<void, StarException> ContentRuntime::replace_(std::optional<StringList> directories,
                                                            std::optional<StringList> paths,
                                                            bool config) {
    if (validating())
        return std::unexpected(StarException("Cannot reload while validating content"));
    std::lock_guard gate(reloads_->builder);
    auto result = ContentTransaction(*reloads_).run(std::move(directories), paths, config);
    if (!result) {
        if (auto error = std::get_if<StarException>(&result.error()))
            return std::unexpected(std::move(*error));
        return std::unexpected(StarException("Content reload cancelled"));
    }
    if (result->notificationError)
        return std::unexpected(std::move(*result->notificationError));
    return {};
}

void ContentRuntime::cleanup_() {
    auto binding = pin();
    auto clean = [](auto& slot) {
        if (auto value = slot.snapshot())
            value->cleanup();
    };
    clean(catalogs_().slot<ObjectDatabase>());
    clean(catalogs_().slot<ItemDatabase>());
    clean(catalogs_().slot<MonsterDatabase>());
    clean(catalogs_().assets);
    clean(catalogs_().slot<TenantDatabase>());
    clean(catalogs_().slot<ImageMetadataDatabase>());
}

void ContentRuntime::clear_asset_cache_() {
    if (auto assets = catalogs_().assets.snapshot())
        assets->clear_cache();
}

std::expected<bool, StarException> ContentRuntime::allow_remote_() {
    return root_.configuration().and_then([](auto const& config) {
        return config->get_path("safe.allowRemoteAssets", true).and_then([](Json const& value) {
            return value.to_bool();
        });
    });
}

std::expected<std::shared_ptr<Assets>, StarException>
ContentRuntime::discover_(Catalogs& catalogs, bool allowRemote,
                          std::shared_ptr<Assets const> previous, std::optional<StringList> dirty) {
    // A cold lazy catalog may be the first caller of assets(). Discovery's
    // own preloads and load scripts are not reads of that catalog.
    AssetReads discovery;
    std::optional<AssetReadScope> isolated;
    if (AssetReadScope::active())
        isolated.emplace(discovery);
    auto directories = root_.settings_.assetDirectories;
    directories.append_range(catalogs.directories);
    auto settings = root_.settings_.assetsSettings;
    if (!catalogs.journal && (settings.autoReload || (settings.incrementalDiscovery &&
                                                      DirectoryWatch::native_notifications()))) {
        auto roots = directories;
        roots.append_range(root_.settings_.assetSources);
        if (!roots.empty()) {
            catalogs.journal = std::make_shared<SourceJournal>(std::move(roots));
            if (settings.autoReload && !catalogs.journal->watching())
                (void)logger_.warn("Asset watching unavailable; manual reload uses full discovery");
        }
    }
    // A cold start may reuse ordering only. Never write a cache inside an
    // asset tree: those writes would themselves be observable as mod edits.
    if (!previous) {
        auto storage = absolute_asset_path(root_.settings_.storageDirectory);
        auto overlaps = [&](String const& path) {
            auto parent = absolute_asset_path(path);
            return !parent || *parent == *storage ||
                   storage->utf8().starts_with(parent->utf8() + "/");
        };
        if (storage && !std::ranges::any_of(directories, overlaps) &&
            !std::ranges::any_of(root_.settings_.assetSources, overlaps)) {
            auto location = File::relative_to(*storage, ".asset-index-v1");
            if (!File::is_symlink(location).value_or(true))
                settings.directoryIndex = std::move(location);
        }
    }
    settings.allowRemoteAssets = settings.allowRemoteAssets && allowRemote;
    auto loaded =
        Assets::create_discovered(logger_, root_.random(), root_.log_map(), std::move(settings),
                                  directories, root_.settings_.assetSources, true,
                                  std::move(previous), std::move(dirty));
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    auto logged = logger_.info("Assets digest is {}", hex_encode((*loaded)->digest()));
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    auto lease = std::make_shared<ReloadQueue::Lease>();
    lease->queue = reloads_;
    lease->assets = std::move(*loaded);
    auto assets = std::shared_ptr<Assets>(lease, lease->assets.get());
    {
        std::lock_guard lock(reloads_->mutex);
        std::erase_if(reloads_->live, [](auto const& entry) { return entry.assets.expired(); });
        reloads_->live.push_back({publication(), assets});
    }
    return assets;
}

std::expected<std::shared_ptr<Assets const>, StarException>
ContentRuntime::read_(std::type_identity<Assets>) {
    auto& catalogs = catalogs_();
    auto& slot = catalogs.assets;
    auto ticket = slot.failures.load(std::memory_order_acquire);
    std::unique_lock lock(slot.mutex);
    if (slot.value)
        return slot.value;
    lock.unlock();
    auto allowed = allow_remote_();
    if (!allowed)
        return std::unexpected(std::move(allowed.error()));
    lock.lock();
    return slot.load_locked(logger_, ticket, [this, &catalogs, allowRemote = *allowed] {
        return discover_(catalogs, allowRemote, {}, {});
    });
}

std::expected<AssetGraph, StarException> ContentRuntime::asset_graph() {
    auto binding = pin();
    auto loaded = get<Assets>();
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    return AssetGraph::create(publication(), std::move(*loaded));
}

std::expected<std::shared_ptr<ObjectDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<ObjectDatabase>) {
    return load_resource_(catalogs_().slot<ObjectDatabase>());
}

std::expected<std::shared_ptr<PlantDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<PlantDatabase>) {
    return load_resource_(catalogs_().slot<PlantDatabase>());
}

std::expected<std::shared_ptr<ProjectileDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<ProjectileDatabase>) {
    return load_resource_(catalogs_().slot<ProjectileDatabase>());
}

std::expected<std::shared_ptr<MonsterDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<MonsterDatabase>) {
    return load_resource_(catalogs_().slot<MonsterDatabase>());
}

std::expected<std::shared_ptr<NpcDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<NpcDatabase>) {
    return load_resource_(catalogs_().slot<NpcDatabase>());
}

std::expected<std::shared_ptr<StagehandDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<StagehandDatabase>) {
    return load_resource_(catalogs_().slot<StagehandDatabase>());
}

std::expected<std::shared_ptr<VehicleDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<VehicleDatabase>) {
    return load_resource_(catalogs_().slot<VehicleDatabase>());
}

std::expected<std::shared_ptr<PlayerFactory const>, StarException>
ContentRuntime::read_(std::type_identity<PlayerFactory>) {
    return load_resource_(catalogs_().slot<PlayerFactory>());
}

std::expected<std::shared_ptr<EntityFactory const>, StarException>
ContentRuntime::read_(std::type_identity<EntityFactory>) {
    return load_resource_(catalogs_().slot<EntityFactory>());
}

std::expected<std::shared_ptr<PatternedNameGenerator const>, StarException>
ContentRuntime::read_(std::type_identity<PatternedNameGenerator>) {
    return load_resource_(catalogs_().slot<PatternedNameGenerator>());
}

std::expected<std::shared_ptr<ItemDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<ItemDatabase>) {
    return load_resource_(catalogs_().slot<ItemDatabase>());
}

std::expected<std::shared_ptr<MaterialDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<MaterialDatabase>) {
    return load_resource_(catalogs_().slot<MaterialDatabase>(),
                          [this]()
                              -> std::expected<std::shared_ptr<MaterialDatabase>, StarException> {
                              auto assetDatabase = get<Assets>();
                              if (!assetDatabase)
                                  return std::unexpected(std::move(assetDatabase.error()));
                              auto particles = get<ParticleDatabase>();
                              if (!particles)
                                  return std::unexpected(std::move(particles.error()));
                              auto metadata = get<ImageMetadataDatabase>();
                              if (!metadata)
                                  return std::unexpected(std::move(metadata.error()));
                              return MaterialDatabase::create(**assetDatabase, **particles,
                                                              **metadata, logger_, root_.random());
                          });
}

std::expected<std::shared_ptr<TerrainDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<TerrainDatabase>) {
    return load_resource_(catalogs_().slot<TerrainDatabase>(), [this] {
        return get<Assets>().and_then([](std::shared_ptr<Assets const> const& source) {
            return TerrainDatabase::create(*source);
        });
    });
}

std::expected<std::shared_ptr<BiomeDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<BiomeDatabase>) {
    return load_resource_(catalogs_().slot<BiomeDatabase>());
}

std::expected<std::shared_ptr<LiquidsDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<LiquidsDatabase>) {
    return load_resource_(catalogs_().slot<LiquidsDatabase>(),
                          [this]()
                              -> std::expected<std::shared_ptr<LiquidsDatabase>, StarException> {
                              auto assetDatabase = get<Assets>();
                              if (!assetDatabase)
                                  return std::unexpected(std::move(assetDatabase.error()));
                              auto materials = get<MaterialDatabase>();
                              if (!materials)
                                  return std::unexpected(std::move(materials.error()));
                              return LiquidsDatabase::create(**assetDatabase, **materials);
                          });
}

std::expected<std::shared_ptr<StatusEffectDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<StatusEffectDatabase>) {
    return load_resource_(catalogs_().slot<StatusEffectDatabase>(), [this] {
        return get<Assets>().and_then([](std::shared_ptr<Assets const> const& source) {
            return StatusEffectDatabase::create(*source);
        });
    });
}

std::expected<std::shared_ptr<DamageDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<DamageDatabase>) {
    return load_resource_(catalogs_().slot<DamageDatabase>(), [this] {
        return get<Assets>().and_then([](std::shared_ptr<Assets const> const& source) {
            return DamageDatabase::create(*source);
        });
    });
}

std::expected<std::shared_ptr<ParticleDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<ParticleDatabase>) {
    return load_resource_(catalogs_().slot<ParticleDatabase>());
}

std::expected<std::shared_ptr<EffectSourceDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<EffectSourceDatabase>) {
    return load_resource_(catalogs_().slot<EffectSourceDatabase>());
}

std::expected<std::shared_ptr<FunctionDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<FunctionDatabase>) {
    return load_resource_(catalogs_().slot<FunctionDatabase>(), [this] {
        return get<Assets>().and_then([](std::shared_ptr<Assets const> const& source) {
            return FunctionDatabase::create(*source);
        });
    });
}

std::expected<std::shared_ptr<TreasureDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<TreasureDatabase>) {
    return load_resource_(catalogs_().slot<TreasureDatabase>());
}

std::expected<std::shared_ptr<DungeonDefinitions const>, StarException>
ContentRuntime::read_(std::type_identity<DungeonDefinitions>) {
    return load_resource_(catalogs_().slot<DungeonDefinitions>());
}

std::expected<std::shared_ptr<TilesetDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<TilesetDatabase>) {
    return load_resource_(catalogs_().slot<TilesetDatabase>());
}

std::expected<std::shared_ptr<StatisticsDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<StatisticsDatabase>) {
    return load_resource_(catalogs_().slot<StatisticsDatabase>());
}

std::expected<std::shared_ptr<EmoteProcessor const>, StarException>
ContentRuntime::read_(std::type_identity<EmoteProcessor>) {
    return load_resource_(catalogs_().slot<EmoteProcessor>(), [this] {
        return get<Assets>().and_then([](std::shared_ptr<Assets const> const& source) {
            return EmoteProcessor::create(*source);
        });
    });
}

std::expected<std::shared_ptr<SpeciesDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<SpeciesDatabase>) {
    return load_resource_(catalogs_().slot<SpeciesDatabase>());
}

std::expected<std::shared_ptr<ImageMetadataDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<ImageMetadataDatabase>) {
    return load_resource_(catalogs_().slot<ImageMetadataDatabase>(),
                          [this]() -> std::expected<std::shared_ptr<ImageMetadataDatabase>,
                                                    StarException> {
                              return std::make_shared<ImageMetadataDatabase>(root_);
                          });
}

std::expected<std::shared_ptr<VersioningDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<VersioningDatabase>) {
    return load_resource_(catalogs_().slot<VersioningDatabase>());
}

std::expected<std::shared_ptr<QuestTemplateDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<QuestTemplateDatabase>) {
    return load_resource_(catalogs_().slot<QuestTemplateDatabase>(), [this] {
        return get<Assets>().and_then([this](std::shared_ptr<Assets const> const& assets) {
            return QuestTemplateDatabase::create(*assets, logger_);
        });
    });
}

std::expected<std::shared_ptr<AiDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<AiDatabase>) {
    return load_resource_(catalogs_().slot<AiDatabase>());
}

std::expected<std::shared_ptr<TechDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<TechDatabase>) {
    return load_resource_(catalogs_().slot<TechDatabase>(), [this] {
        return get<Assets>().and_then([](std::shared_ptr<Assets const> const& assets) {
            return TechDatabase::create(*assets);
        });
    });
}

std::expected<std::shared_ptr<CodexDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<CodexDatabase>) {
    return load_resource_(catalogs_().slot<CodexDatabase>(), [this] {
        return get<Assets>().and_then([](std::shared_ptr<Assets const> const& assets) {
            return CodexDatabase::create(*assets);
        });
    });
}

std::expected<std::shared_ptr<BehaviorDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<BehaviorDatabase>) {
    return load_resource_(catalogs_().slot<BehaviorDatabase>(), [this] {
        return get<Assets>().and_then([](std::shared_ptr<Assets const> assets) {
            return BehaviorDatabase::create(std::move(assets));
        });
    });
}

std::expected<std::shared_ptr<TenantDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<TenantDatabase>) {
    return load_resource_(catalogs_().slot<TenantDatabase>());
}

std::expected<std::shared_ptr<DanceDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<DanceDatabase>) {
    return load_resource_(catalogs_().slot<DanceDatabase>(), [this] {
        return get<Assets>().and_then([this](std::shared_ptr<Assets const> const& source) {
            return DanceDatabase::create(*source, logger_);
        });
    });
}

std::expected<std::shared_ptr<SpawnTypeDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<SpawnTypeDatabase>) {
    return load_resource_(catalogs_().slot<SpawnTypeDatabase>(), [this] {
        return get<Assets>().and_then([](std::shared_ptr<Assets const> const& source) {
            return SpawnTypeDatabase::create(*source);
        });
    });
}

std::expected<std::shared_ptr<RadioMessageDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<RadioMessageDatabase>) {
    return load_resource_(catalogs_().slot<RadioMessageDatabase>());
}

std::expected<std::shared_ptr<CollectionDatabase const>, StarException>
ContentRuntime::read_(std::type_identity<CollectionDatabase>) {
    return load_resource_(catalogs_().slot<CollectionDatabase>());
}

}  // namespace Star
