module;
import std;
import star.assets;
import star.asset_graph;
import star.asset_dependencies;
import star.resource_graph;
import star.resource_budget;
import star.resource_loader;
import star.task;
import star.format;
import star.string;
import star.logging;
import star.list;

namespace Star {
class Root;
class ItemDatabase;
class MaterialDatabase;
class ObjectDatabase;
class PlantDatabase;
class ProjectileDatabase;
class MonsterDatabase;
class NpcDatabase;
class StagehandDatabase;
class VehicleDatabase;
class PlayerFactory;
class EntityFactory;
class TerrainDatabase;
class BiomeDatabase;
class LiquidsDatabase;
class StatusEffectDatabase;
class DamageDatabase;
class ParticleDatabase;
class EffectSourceDatabase;
class FunctionDatabase;
class TreasureDatabase;
class DungeonDefinitions;
class TilesetDatabase;
class StatisticsDatabase;
class EmoteProcessor;
class SpeciesDatabase;
class ImageMetadataDatabase;
class VersioningDatabase;
class QuestTemplateDatabase;
class AiDatabase;
class TechDatabase;
class CodexDatabase;
class BehaviorDatabase;
class TenantDatabase;
class PatternedNameGenerator;
class DanceDatabase;
class SpawnTypeDatabase;
class RadioMessageDatabase;
class CollectionDatabase;

class ContentRuntime;
class ContentGeneration;
class ContentTransaction;
class ContentBinding;
class Configuration;

// A transferable read lease. Bind on the executing thread, never across
// co_await. As with a catalog handle, the Root must outlive the lease.
class ContentSnapshot final {
public:
    [[nodiscard]] ContentBinding bind() const;
    std::uint64_t publication() const noexcept;
    template <typename T>
    [[nodiscard]] std::expected<std::shared_ptr<T const>, StarException> get() const;
    [[nodiscard]] std::expected<void, StarException> load(ResourceKey key) const;
private:
    friend class ContentRuntime;
    friend class ContentBinding;
    friend class ContentTransaction;
    ContentSnapshot(ContentRuntime& runtime, std::shared_ptr<ContentGeneration const> generation)
        : runtime_(runtime),
          generation_(std::move(generation)) {}
    std::reference_wrapper<ContentRuntime> runtime_;
    std::shared_ptr<ContentGeneration const> generation_;
};

class ContentBinding final {
public:
    ContentBinding(ContentBinding const&) = delete;
    ContentBinding& operator=(ContentBinding const&) = delete;
    ~ContentBinding();
private:
    friend class ContentRuntime;
    friend class ContentSnapshot;
    using Link = std::optional<std::reference_wrapper<ContentBinding const>>;
    explicit ContentBinding(ContentSnapshot snapshot);
    explicit ContentBinding(std::reference_wrapper<ContentSnapshot const> inherited);
    static Link find_(ContentRuntime const& runtime) noexcept;
    static thread_local Link gCurrent;
    std::optional<ContentSnapshot> owned_;
    std::reference_wrapper<ContentSnapshot const> view_;
    Link previous_;
};

struct ContentBuildContext {
    ContentSnapshot snapshot;
    ResourceMask requested = ALL_RESOURCES;
    std::optional<std::reference_wrapper<std::atomic<ResourceMask>>> completed{};
};

enum class ReloadPhase {
    Idle,
    Queued,
    Discovering,
    Building,
    Validating,
    Published,
    Failed,
    Cancelled
};

// A small, immutable explanation of the transaction, never a lease on its data.
struct ReloadAnalysis {
    std::chrono::nanoseconds discovery{};
    std::chrono::nanoseconds comparison{};
    AssetIndexStats index{};
    ResourceUsage inherited{};
    ResourceMask direct = 0;
    ResourceMask affected = 0;
    ResourceMask rebuilt = 0;
    ResourceMask reused = 0;
    std::size_t changedPaths = 0;
    StringList examples;
    bool sources = false;
    bool permissions = false;
    bool incremental = false;

    std::optional<double> catalog_reuse_rate() const noexcept {
        auto count = std::popcount(rebuilt | reused);
        if (!count)
            return {};
        return static_cast<double>(std::popcount(reused)) / count;
    }
};

struct GenerationUsage {
    std::uint64_t publication;
    AssetIndexStats index;
    ResourceUsage cache;
    std::uint64_t sharedWithCurrent = 0;
};

struct ContentDiagnostics {
    ResourceBudget budget;
    ResourceUsage gpu;
    std::optional<GenerationUsage> current;
    std::vector<GenerationUsage> retained;
    std::uint64_t pendingRetirements = 0;
    std::uint64_t retired = 0;
    bool watching = false;
};

struct ReloadResult {
    std::uint64_t publication = 0;
    ResourceMask rebuilt = 0;
    ResourceMask reused = 0;
    std::chrono::nanoseconds elapsed{};
    std::shared_ptr<ResourceLoadReport const> report;
    std::shared_ptr<ReloadAnalysis const> analysis;
    // Listener failures are post-commit diagnostics, not a failed transaction.
    std::optional<StarException> notificationError;
};

struct ReloadProgress {
    ReloadPhase phase = ReloadPhase::Idle;
    std::uint64_t candidate = 0;
    ResourceMask requested = 0;
    ResourceMask completed = 0;
    std::chrono::nanoseconds elapsed{};
    std::optional<StarException> failure;
    std::shared_ptr<ResourceLoadReport const> report;
    std::shared_ptr<ReloadAnalysis const> analysis;
};

// Captures a particular catalog, not a key which resolves again on dereference.
// Like the existing database owners, handles may span replacements but must
// retire before the Root whose services some databases borrow.
template <typename T>
class ResourceHandle final {
public:
    AssetGeneration generation() const noexcept {
        return generation_;
    }
    T const& get() const& noexcept {
        return *value_;
    }
    T const& get() const&& = delete;
    std::shared_ptr<T const> owner() const {
        return value_;
    }
private:
    template <typename...>
    friend class ResourceSnapshot;
    ResourceHandle(AssetGeneration generation, std::shared_ptr<T const> value)
        : generation_(generation),
          value_(std::move(value)) {}
    AssetGeneration generation_;
    std::shared_ptr<T const> value_;
};

// The snapshot can also bind nested Root calls made by a lazy consumer.
template <typename... T>
class ResourceSnapshot final {
public:
    AssetGeneration generation() const noexcept {
        return graph_.generation();
    }
    [[nodiscard]] ContentBinding bind() const {
        return content_.bind();
    }
    AssetGraph const& graph() const& noexcept {
        return graph_;
    }
    AssetGraph const& graph() const&& = delete;
    Assets const& assets() const& noexcept {
        return graph_.assets();
    }
    Assets const& assets() const&& = delete;
    template <typename Database>
    ResourceHandle<Database> const& get() const& noexcept {
        return std::get<ResourceHandle<Database>>(handles_);
    }
    template <typename Database>
    ResourceHandle<Database> const& get() const&& = delete;
private:
    friend class ContentRuntime;
    ResourceSnapshot(ContentSnapshot content, AssetGraph graph, std::shared_ptr<T const>... values)
        : content_(std::move(content)),
          graph_(std::move(graph)),
          handles_(ResourceHandle<T>(graph_.generation(), std::move(values))...) {}
    ContentSnapshot content_;
    AssetGraph graph_;
    std::tuple<ResourceHandle<T>...> handles_;
};

class ContentRuntime final {
public:
    ContentRuntime(ContentRuntime const&) = delete;
    ContentRuntime& operator=(ContentRuntime const&) = delete;
    ~ContentRuntime();

    std::uint64_t publication() const noexcept;
    bool validating() const noexcept;
    [[nodiscard]] ContentSnapshot capture();
    [[nodiscard]] ContentBinding pin();
    [[nodiscard]] ReloadProgress reload_progress() const;
    // Samples live generations on demand. Does not trigger a lazy load.
    [[nodiscard]] ContentDiagnostics diagnostics() const;
    void cancel_reload();
    template <typename T>
    [[nodiscard]] std::expected<std::shared_ptr<T const>, StarException> get() {
        auto binding = pin();
        return read_(std::type_identity<T>{});
    }
    [[nodiscard]] std::expected<AssetGraph, StarException> asset_graph();
    [[nodiscard]] std::expected<void, StarException> load(ResourceKey key);

    // A lazy cache producer can run long after its catalog factory. Register
    // only misses, and never let a retired producer update a replacement.
    class Observation final {
    public:
        Observation(Observation const&) = delete;
        Observation& operator=(Observation const&) = delete;
        ~Observation();
        template <typename T>
        void depends_on() noexcept {
            dependencies_ |= resource_bit(RESOURCE_KEY<T>);
        }
    private:
        friend class ContentRuntime;
        Observation(ContentRuntime& runtime, ResourceKey key,
                    std::function<bool(std::shared_ptr<void const> const&)> const& matches);
        bool building_ = true;
        Observation(ContentRuntime& runtime, ResourceKey key);
        ContentRuntime& runtime_;
        ContentBinding binding_;
        ResourceKey key_;
        std::uint64_t serial_ = 0;
        AssetReads reads_;
        AssetReadScope scope_{reads_};
        ResourceMask dependencies_ = 0;
        std::optional<std::reference_wrapper<Observation>> previous_;
        static thread_local std::optional<std::reference_wrapper<Observation>> gCurrent;
    };

    template <typename T>
    [[nodiscard]] Observation observe(T const& owner) {
        return Observation(*this, RESOURCE_KEY<T>, [&owner](auto const& published) {
            return published.get() == std::addressof(owner);
        });
    }

    template <typename... T>
    [[nodiscard]] std::expected<ResourceSnapshot<T...>, StarException> snapshot() {
        auto content = capture();
        auto binding = content.bind();
        auto graph = asset_graph();
        if (!graph)
            return std::unexpected(std::move(graph.error()));
        std::tuple<std::shared_ptr<T const>...> values;
        if constexpr (sizeof...(T) != 0) {
            std::optional<StarException> failure;
            auto acquire = [&]<typename Database>(std::shared_ptr<Database const>& out) {
                auto resource = get<Database>();
                if (!resource) {
                    failure.emplace(std::move(resource.error()));
                    return false;
                }
                out = std::move(*resource);
                return true;
            };
            if (!(acquire(std::get<std::shared_ptr<T const>>(values)) && ...))
                return std::unexpected(std::move(*failure));
        }
        return ResourceSnapshot<T...>(std::move(content), std::move(*graph),
                                      std::move(std::get<std::shared_ptr<T const>>(values))...);
    }
private:
    friend class Root;
    friend class ContentGeneration;
    friend class ContentTransaction;
    explicit ContentRuntime(Root& root);
    struct Catalogs;
    struct ReloadQueue;
    Catalogs& catalogs_() const;
    [[nodiscard]] std::expected<void, StarException>
    replace_(std::optional<StringList> directories, std::optional<StringList> paths, bool config);
    [[nodiscard]] Task<ReloadResult> reload_async_(std::optional<StringList> paths);
    void shutdown_();
    [[nodiscard]] std::expected<std::shared_ptr<Assets>, StarException>
    discover_(Catalogs& catalogs, bool allowRemote, std::shared_ptr<Assets const> previous = {},
              std::optional<StringList> dirty = {});
    void poll_changes_();
    [[nodiscard]] std::expected<bool, StarException> allow_remote_();
    [[nodiscard]] std::expected<void, StarException> enter_(ResourceKey key);
    void publish_(Observation& build, std::shared_ptr<void const> const& owner);
    void stage_(StringList directories);
    void cleanup_();
    void clear_asset_cache_();

    template <typename T>
    struct ResourceSlot {
        std::mutex mutex;
        std::shared_ptr<T> value;
        // Requests already queued behind a failed producer share its error.
        // A request starting after the failure can retry without a reload.
        std::atomic<std::uint64_t> failures{0};
        std::optional<StarException> lastFailure;
        std::shared_ptr<T> snapshot() {
            std::lock_guard lock(mutex);
            return value;
        }
        // Requires mutex. A failed build or diagnostic never poisons a slot.
        template <typename Factory>
        [[nodiscard]] std::expected<std::shared_ptr<T>, StarException>
        load_locked(Logger& logger, std::uint64_t ticket, Factory&& factory) {
            if (!value) {
                if (lastFailure && failures.load(std::memory_order_relaxed) != ticket)
                    return std::unexpected(*lastFailure);
                auto fail =
                    [&](StarException error) -> std::expected<std::shared_ptr<T>, StarException> {
                    lastFailure = std::move(error);
                    failures.fetch_add(1, std::memory_order_release);
                    return std::unexpected(*lastFailure);
                };
                constexpr auto NAME = RESOURCE_DESCRIPTORS[resource_index(RESOURCE_KEY<T>)].name;
                auto const startedAt = std::chrono::steady_clock::now();
                auto loaded = std::forward<Factory>(factory)();
                if (!loaded)
                    return fail(std::move(loaded.error()));
                auto elapsed =
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - startedAt);
                auto logged = logger.info("Root: Loaded {} in {} seconds", NAME, elapsed.count());
                if (!logged)
                    return fail(std::move(logged.error()));
                lastFailure.reset();
                value = std::move(*loaded);
            }
            return value;
        }
    };

    template <typename T, typename Factory>
    [[nodiscard]] std::expected<std::shared_ptr<T>, StarException>
    load_resource_(ResourceSlot<T>& slot, Factory&& factory) {
        constexpr auto KEY = RESOURCE_KEY<T>;
        if (auto entered = enter_(KEY); !entered)
            return std::unexpected(std::move(entered.error()));
        auto ticket = slot.failures.load(std::memory_order_acquire);
        std::lock_guard lock(slot.mutex);
        if (slot.value)
            return slot.value;
        Observation build(*this, KEY);
        auto loaded = slot.load_locked(logger_, ticket, std::forward<Factory>(factory));
        if (loaded)
            publish_(build, *loaded);
        return loaded;
    }
    template <typename T>
    [[nodiscard]] std::expected<std::shared_ptr<T>, StarException>
    load_resource_(ResourceSlot<T>& slot) {
        return load_resource_(slot, [this] { return T::create(root_); });
    }
    std::expected<std::shared_ptr<Assets const>, StarException> read_(std::type_identity<Assets>);
    std::expected<std::shared_ptr<EntityFactory const>, StarException>
        read_(std::type_identity<EntityFactory>);
    std::expected<std::shared_ptr<SpeciesDatabase const>, StarException>
        read_(std::type_identity<SpeciesDatabase>);
    std::expected<std::shared_ptr<ItemDatabase const>, StarException>
        read_(std::type_identity<ItemDatabase>);
    std::expected<std::shared_ptr<ObjectDatabase const>, StarException>
        read_(std::type_identity<ObjectDatabase>);
    std::expected<std::shared_ptr<PlayerFactory const>, StarException>
        read_(std::type_identity<PlayerFactory>);
    std::expected<std::shared_ptr<NpcDatabase const>, StarException>
        read_(std::type_identity<NpcDatabase>);
    std::expected<std::shared_ptr<StagehandDatabase const>, StarException>
        read_(std::type_identity<StagehandDatabase>);
    std::expected<std::shared_ptr<VehicleDatabase const>, StarException>
        read_(std::type_identity<VehicleDatabase>);
    std::expected<std::shared_ptr<MonsterDatabase const>, StarException>
        read_(std::type_identity<MonsterDatabase>);
    std::expected<std::shared_ptr<PlantDatabase const>, StarException>
        read_(std::type_identity<PlantDatabase>);
    std::expected<std::shared_ptr<ProjectileDatabase const>, StarException>
        read_(std::type_identity<ProjectileDatabase>);
    std::expected<std::shared_ptr<BiomeDatabase const>, StarException>
        read_(std::type_identity<BiomeDatabase>);
    std::expected<std::shared_ptr<DungeonDefinitions const>, StarException>
        read_(std::type_identity<DungeonDefinitions>);
    std::expected<std::shared_ptr<TilesetDatabase const>, StarException>
        read_(std::type_identity<TilesetDatabase>);
    std::expected<std::shared_ptr<StatisticsDatabase const>, StarException>
        read_(std::type_identity<StatisticsDatabase>);
    std::expected<std::shared_ptr<LiquidsDatabase const>, StarException>
        read_(std::type_identity<LiquidsDatabase>);
    std::expected<std::shared_ptr<MaterialDatabase const>, StarException>
        read_(std::type_identity<MaterialDatabase>);
    std::expected<std::shared_ptr<DamageDatabase const>, StarException>
        read_(std::type_identity<DamageDatabase>);
    std::expected<std::shared_ptr<EffectSourceDatabase const>, StarException>
        read_(std::type_identity<EffectSourceDatabase>);
    std::expected<std::shared_ptr<StatusEffectDatabase const>, StarException>
        read_(std::type_identity<StatusEffectDatabase>);
    std::expected<std::shared_ptr<TreasureDatabase const>, StarException>
        read_(std::type_identity<TreasureDatabase>);
    std::expected<std::shared_ptr<CodexDatabase const>, StarException>
        read_(std::type_identity<CodexDatabase>);
    std::expected<std::shared_ptr<BehaviorDatabase const>, StarException>
        read_(std::type_identity<BehaviorDatabase>);
    std::expected<std::shared_ptr<TechDatabase const>, StarException>
        read_(std::type_identity<TechDatabase>);
    std::expected<std::shared_ptr<AiDatabase const>, StarException>
        read_(std::type_identity<AiDatabase>);
    std::expected<std::shared_ptr<QuestTemplateDatabase const>, StarException>
        read_(std::type_identity<QuestTemplateDatabase>);
    std::expected<std::shared_ptr<EmoteProcessor const>, StarException>
        read_(std::type_identity<EmoteProcessor>);
    std::expected<std::shared_ptr<TerrainDatabase const>, StarException>
        read_(std::type_identity<TerrainDatabase>);
    std::expected<std::shared_ptr<ParticleDatabase const>, StarException>
        read_(std::type_identity<ParticleDatabase>);
    std::expected<std::shared_ptr<VersioningDatabase const>, StarException>
        read_(std::type_identity<VersioningDatabase>);
    std::expected<std::shared_ptr<FunctionDatabase const>, StarException>
        read_(std::type_identity<FunctionDatabase>);
    std::expected<std::shared_ptr<ImageMetadataDatabase const>, StarException>
        read_(std::type_identity<ImageMetadataDatabase>);
    std::expected<std::shared_ptr<TenantDatabase const>, StarException>
        read_(std::type_identity<TenantDatabase>);
    std::expected<std::shared_ptr<PatternedNameGenerator const>, StarException>
        read_(std::type_identity<PatternedNameGenerator>);
    std::expected<std::shared_ptr<DanceDatabase const>, StarException>
        read_(std::type_identity<DanceDatabase>);
    std::expected<std::shared_ptr<SpawnTypeDatabase const>, StarException>
        read_(std::type_identity<SpawnTypeDatabase>);
    std::expected<std::shared_ptr<RadioMessageDatabase const>, StarException>
        read_(std::type_identity<RadioMessageDatabase>);
    std::expected<std::shared_ptr<CollectionDatabase const>, StarException>
        read_(std::type_identity<CollectionDatabase>);

    Root& root_;
    Logger& logger_;
    ResourceSlot<Configuration>& configuration_slot_();
    std::unordered_map<std::string, String>& provisional_ids_();
    // The supported libc++ versions do not all implement atomic<shared_ptr>.
    // Only acquiring a new lease or swapping the owner takes this lock.
    std::shared_ptr<ContentGeneration const> current_() const noexcept;
    mutable std::mutex publicationMutex_;
    std::shared_ptr<ContentGeneration const> published_;
    std::shared_ptr<ReloadQueue> reloads_;
};

template <typename T>
std::expected<std::shared_ptr<T const>, StarException> ContentSnapshot::get() const {
    auto binding = bind();
    return runtime_.get().get<T>();
}
}  // namespace Star

export module star.content_runtime;
export namespace Star {
using ::Star::AssetGeneration;
using ::Star::ContentRuntime;
using ::Star::ContentBinding;
using ::Star::ContentBuildContext;
using ::Star::ContentSnapshot;
using ::Star::ContentDiagnostics;
using ::Star::GenerationUsage;
using ::Star::ReloadAnalysis;
using ::Star::ReloadPhase;
using ::Star::ReloadProgress;
using ::Star::ReloadResult;
using ::Star::ResourceHandle;
using ::Star::ResourceSnapshot;
}  // namespace Star
