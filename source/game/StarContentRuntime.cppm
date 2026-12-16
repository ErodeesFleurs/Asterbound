module;
import std;
import star.assets;
import star.asset_graph;
import star.format;
import star.string;
import star.logging;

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

// Pin only the requested catalogs. Access cannot trigger new loads or silently
// fall through to the next publication. In-place hot reload is still observable
// on the shared Assets object; the captured epoch lets a reader detect it.
template <typename... T>
class ResourceSnapshot final {
public:
    AssetGeneration generation() const noexcept {
        return graph_.generation();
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
    ResourceSnapshot(AssetGraph graph, std::shared_ptr<T const>... values)
        : graph_(std::move(graph)),
          handles_(ResourceHandle<T>(graph_.generation(), std::move(values))...) {}
    AssetGraph graph_;
    std::tuple<ResourceHandle<T>...> handles_;
};

class ContentRuntime final {
public:
    ContentRuntime(ContentRuntime const&) = delete;
    ContentRuntime& operator=(ContentRuntime const&) = delete;
    ~ContentRuntime();

    std::uint64_t publication() const noexcept {
        return publication_.load(std::memory_order_acquire);
    }
    template <typename T>
    [[nodiscard]] std::expected<std::shared_ptr<T const>, StarException> get() {
        return read_(std::type_identity<T>{});
    }
    [[nodiscard]] std::expected<AssetGraph, StarException> asset_graph();

    template <typename... T>
    [[nodiscard]] std::expected<ResourceSnapshot<T...>, StarException> snapshot() {
        for (;;) {
            auto graph = asset_graph();
            if (!graph)
                return std::unexpected(std::move(graph.error()));
            if constexpr (sizeof...(T) == 0) {
                return ResourceSnapshot<>(std::move(*graph));
            } else {
                std::tuple<std::shared_ptr<T const>...> values;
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
                bool success = (acquire(std::get<std::shared_ptr<T const>>(values)) && ...);
                // Each factory can recursively request dependencies. Do not hold
                // a publication lock across those calls. Retry stale errors too.
                if (graph->publication_generation() != publication() ||
                    graph->reload_epoch() != graph->assets().reload_epoch())
                    continue;
                if (!success)
                    return std::unexpected(std::move(*failure));
                return ResourceSnapshot<T...>(std::move(*graph),
                                              std::move(
                                                  std::get<std::shared_ptr<T const>>(values))...);
            }
        }
    }
private:
    friend class Root;
    explicit ContentRuntime(Root& root);
    [[nodiscard]] std::expected<void, StarException>
    replace_(std::optional<StringList> directories);
    void stage_(StringList directories);
    void cleanup_();
    void clear_asset_cache_();

    template <typename T>
    struct ResourceSlot {
        std::mutex mutex;
        std::shared_ptr<T> value;
        std::shared_ptr<T> snapshot() {
            std::lock_guard lock(mutex);
            return value;
        }
        // Requires mutex. A failed build or diagnostic never poisons a slot.
        template <typename Factory>
        [[nodiscard]] std::expected<std::shared_ptr<T>, StarException>
        load_locked(Logger& logger, std::string_view name, Factory&& factory) {
            if (!value) {
                auto const startedAt = std::chrono::steady_clock::now();
                auto loaded = std::forward<Factory>(factory)();
                if (!loaded)
                    return std::unexpected(std::move(loaded.error()));
                auto elapsed =
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - startedAt);
                auto logged = logger.info("Root: Loaded {} in {} seconds", name, elapsed.count());
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
                value = std::move(*loaded);
            }
            return value;
        }
    };

    template <typename T, typename Factory>
    [[nodiscard]] std::expected<std::shared_ptr<T>, StarException>
    load_resource_(ResourceSlot<T>& slot, std::string_view name, Factory&& factory) {
        std::lock_guard lock(slot.mutex);
        return slot.load_locked(logger_, name, std::forward<Factory>(factory));
    }
    template <typename T>
    [[nodiscard]] std::expected<std::shared_ptr<T>, StarException>
    load_resource_(ResourceSlot<T>& slot, std::string_view name) {
        return load_resource_(slot, name, [this] { return T::create(root_); });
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
    std::atomic<std::uint64_t> publication_{0};
    // Both staging and cold discovery are serialized by assets_.mutex.
    StringList modDirectories_;
    ResourceSlot<Assets> assets_;
    struct Catalogs;
    std::unique_ptr<Catalogs> catalogs_;
};
}  // namespace Star

export module star.content_runtime;
export namespace Star {
using ::Star::AssetGeneration;
using ::Star::ContentRuntime;
using ::Star::ResourceHandle;
using ::Star::ResourceSnapshot;
}  // namespace Star
