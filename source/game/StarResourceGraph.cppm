module;
import std;

namespace Star {

class Configuration;
class Assets;
class EntityFactory;
class SpeciesDatabase;
class ItemDatabase;
class ObjectDatabase;
class PlayerFactory;
class NpcDatabase;
class StagehandDatabase;
class VehicleDatabase;
class MonsterDatabase;
class PlantDatabase;
class ProjectileDatabase;
class BiomeDatabase;
class DungeonDefinitions;
class TilesetDatabase;
class StatisticsDatabase;
class LiquidsDatabase;
class MaterialDatabase;
class DamageDatabase;
class EffectSourceDatabase;
class StatusEffectDatabase;
class TreasureDatabase;
class CodexDatabase;
class BehaviorDatabase;
class TechDatabase;
class AiDatabase;
class QuestTemplateDatabase;
class EmoteProcessor;
class TerrainDatabase;
class ParticleDatabase;
class VersioningDatabase;
class FunctionDatabase;
class ImageMetadataDatabase;
class TenantDatabase;
class PatternedNameGenerator;
class DanceDatabase;
class SpawnTypeDatabase;
class RadioMessageDatabase;
class CollectionDatabase;

// Keys are process-local, never serialized or used as lock ranks.
enum class ResourceKey : std::uint8_t {
    Configuration,
    Assets,
    EntityFactory,
    SpeciesDatabase,
    ItemDatabase,
    ObjectDatabase,
    PlayerFactory,
    NpcDatabase,
    StagehandDatabase,
    VehicleDatabase,
    MonsterDatabase,
    PlantDatabase,
    ProjectileDatabase,
    BiomeDatabase,
    DungeonDefinitions,
    TilesetDatabase,
    StatisticsDatabase,
    LiquidsDatabase,
    MaterialDatabase,
    DamageDatabase,
    EffectSourceDatabase,
    StatusEffectDatabase,
    TreasureDatabase,
    CodexDatabase,
    BehaviorDatabase,
    TechDatabase,
    AiDatabase,
    QuestTemplateDatabase,
    EmoteProcessor,
    TerrainDatabase,
    ParticleDatabase,
    VersioningDatabase,
    FunctionDatabase,
    ImageMetadataDatabase,
    TenantDatabase,
    PatternedNameGenerator,
    DanceDatabase,
    SpawnTypeDatabase,
    RadioMessageDatabase,
    CollectionDatabase,
    Count
};

using ResourceMask = std::uint64_t;
constexpr std::size_t resource_index(ResourceKey key) noexcept {
    return std::to_underlying(key);
}
inline constexpr auto RESOURCE_COUNT = resource_index(ResourceKey::Count);
static_assert(RESOURCE_COUNT < std::numeric_limits<ResourceMask>::digits);
constexpr ResourceMask resource_bit(ResourceKey key) noexcept {
    return ResourceMask{1} << resource_index(key);
}
inline constexpr auto ALL_RESOURCES = resource_bit(ResourceKey::Count) - 1;

struct ResourceDescriptor {
    ResourceKey key;
    std::string_view name;
    ResourceMask dependencies;
};

// A constructor can only read declared inputs. Owners are copied explicitly
// only when a consumer needs to retain a dependency after construction.
template <typename... T>
class ResourceDependencies {
public:
    explicit ResourceDependencies(std::shared_ptr<T const>... owners)
        : owners_(std::move(owners)...) {}

    template <typename D>
    requires(std::same_as<D, T> || ...)
    std::shared_ptr<D const> const& owner() const& noexcept {
        return std::get<std::shared_ptr<D const>>(owners_);
    }
    template <typename D>
    std::shared_ptr<D const> const& owner() const&& = delete;

    template <typename D>
    requires(std::same_as<D, T> || ...)
    D const& get() const& noexcept {
        return *owner<D>();
    }
    template <typename D>
    D const& get() const&& = delete;
private:
    std::tuple<std::shared_ptr<T const>...> owners_;
};

namespace resource_detail {
template <typename T, typename... Dependencies>
struct Entry {
    using Type = T;
    using Inputs = ResourceDependencies<Assets, Dependencies...>;
    ResourceKey key;
    std::string_view name;

    constexpr Entry const& entry(std::type_identity<T>) const noexcept {
        return *this;
    }
    consteval ResourceDescriptor describe(auto const& registry) const {
        auto mask = (resource_bit(ResourceKey::Assets) | ... |
                     resource_bit(registry.template key<Dependencies>()));
        if (std::popcount(mask) != sizeof...(Dependencies) + 1)
            return {};
        return {key, name, mask};
    }
};

template <typename... Entries>
struct Registry : Entries... {
    using Entries::entry...;
    consteval explicit Registry(Entries... entries) : Entries(entries)... {}
    template <typename T>
    consteval ResourceKey key() const {
        if constexpr (std::same_as<T, Assets>)
            return ResourceKey::Assets;
        else if constexpr (std::same_as<T, Configuration>)
            return ResourceKey::Configuration;
        else
            return entry(std::type_identity<T>{}).key;
    }
    template <template <typename> class Slot>
    using Storage = std::tuple<Slot<typename Entries::Type>...>;
    template <template <typename> class Slot>
    static consteval auto make_storage(auto factory) {
        return Storage<Slot>{factory.template operator()<typename Entries::Type>()...};
    }
    consteval auto descriptors() const {
        static_assert(sizeof...(Entries) + 2 == RESOURCE_COUNT);
        std::array<ResourceDescriptor, RESOURCE_COUNT> result{};
        result[0] = {ResourceKey::Configuration, "Configuration", 0};
        result[1] = {ResourceKey::Assets, "Assets", resource_bit(ResourceKey::Configuration)};
        ((result[resource_index(Entries::key)] = Entries::describe(*this)), ...);
        return result;
    }
};
}  // namespace resource_detail

// Only construction prerequisites go here. Lazy runtime reads are observed
// separately. The same types drive injection, scheduling and retirement.
inline constexpr auto RESOURCE_REGISTRY = [] consteval {
    using resource_detail::Entry;
    using K = ResourceKey;
    return resource_detail::
        Registry(Entry<EntityFactory, PlayerFactory, MonsterDatabase, ObjectDatabase,
                       ProjectileDatabase, NpcDatabase, VehicleDatabase,
                       VersioningDatabase>{K::EntityFactory, "EntityFactory"},
                 Entry<SpeciesDatabase>{K::SpeciesDatabase, "SpeciesDatabase"},
                 Entry<ItemDatabase, ObjectDatabase, CodexDatabase, MaterialDatabase,
                       ImageMetadataDatabase>{K::ItemDatabase, "ItemDatabase"},
                 Entry<ObjectDatabase>{K::ObjectDatabase, "ObjectDatabase"},
                 Entry<PlayerFactory>{K::PlayerFactory, "PlayerFactory"},
                 Entry<NpcDatabase>{K::NpcDatabase, "NpcDatabase"},
                 Entry<StagehandDatabase>{K::StagehandDatabase, "StagehandDatabase"},
                 Entry<VehicleDatabase>{K::VehicleDatabase, "VehicleDatabase"},
                 Entry<MonsterDatabase>{K::MonsterDatabase, "MonsterDatabase"},
                 Entry<PlantDatabase>{K::PlantDatabase, "PlantDatabase"},
                 Entry<ProjectileDatabase>{K::ProjectileDatabase, "ProjectileDatabase"},
                 Entry<BiomeDatabase>{K::BiomeDatabase, "BiomeDatabase"},
                 Entry<DungeonDefinitions>{K::DungeonDefinitions, "DungeonDefinitions"},
                 Entry<TilesetDatabase>{K::TilesetDatabase, "TilesetDatabase"},
                 Entry<StatisticsDatabase>{K::StatisticsDatabase, "StatisticsDatabase"},
                 Entry<LiquidsDatabase, MaterialDatabase>{K::LiquidsDatabase, "LiquidsDatabase"},
                 Entry<MaterialDatabase, ParticleDatabase,
                       ImageMetadataDatabase>{K::MaterialDatabase, "MaterialDatabase"},
                 Entry<DamageDatabase>{K::DamageDatabase, "DamageDatabase"},
                 Entry<EffectSourceDatabase>{K::EffectSourceDatabase, "EffectSourceDatabase"},
                 Entry<StatusEffectDatabase>{K::StatusEffectDatabase, "StatusEffectDatabase"},
                 Entry<TreasureDatabase>{K::TreasureDatabase, "TreasureDatabase"},
                 Entry<CodexDatabase>{K::CodexDatabase, "CodexDatabase"},
                 Entry<BehaviorDatabase>{K::BehaviorDatabase, "BehaviorDatabase"},
                 Entry<TechDatabase>{K::TechDatabase, "TechDatabase"},
                 Entry<AiDatabase>{K::AiDatabase, "AiDatabase"},
                 Entry<QuestTemplateDatabase>{K::QuestTemplateDatabase, "QuestTemplateDatabase"},
                 Entry<EmoteProcessor>{K::EmoteProcessor, "EmoteProcessor"},
                 Entry<TerrainDatabase>{K::TerrainDatabase, "TerrainDatabase"},
                 Entry<ParticleDatabase>{K::ParticleDatabase, "ParticleDatabase"},
                 Entry<VersioningDatabase>{K::VersioningDatabase, "VersioningDatabase"},
                 Entry<FunctionDatabase>{K::FunctionDatabase, "FunctionDatabase"},
                 Entry<ImageMetadataDatabase>{K::ImageMetadataDatabase, "ImageMetadataDatabase"},
                 Entry<TenantDatabase>{K::TenantDatabase, "TenantDatabase"},
                 Entry<PatternedNameGenerator>{K::PatternedNameGenerator, "NameGenerator"},
                 Entry<DanceDatabase>{K::DanceDatabase, "DanceDatabase"},
                 Entry<SpawnTypeDatabase>{K::SpawnTypeDatabase, "SpawnTypeDatabase"},
                 Entry<RadioMessageDatabase>{K::RadioMessageDatabase, "RadioMessageDatabase"},
                 Entry<CollectionDatabase>{K::CollectionDatabase, "CollectionDatabase"});
}();

template <typename T>
concept resource_catalog = requires { RESOURCE_REGISTRY.entry(std::type_identity<T>{}); };

template <resource_catalog T>
using ResourceInputs = typename std::remove_cvref_t<decltype(RESOURCE_REGISTRY.entry(
    std::type_identity<T>{}))>::Inputs;

template <typename T>
inline constexpr auto RESOURCE_KEY = RESOURCE_REGISTRY.key<T>();
inline constexpr auto RESOURCE_DESCRIPTORS = RESOURCE_REGISTRY.descriptors();

struct ResourcePlan {
    std::array<ResourceKey, RESOURCE_COUNT> order{};
    std::array<std::size_t, RESOURCE_COUNT> rank{};
    ResourceMask cycle = 0;
    bool valid = false;
};

constexpr ResourcePlan plan_resources(std::array<ResourceDescriptor, RESOURCE_COUNT> const& graph) {
    ResourcePlan plan;
    for (std::size_t i = 0; i < graph.size(); ++i) {
        auto const& entry = graph[i];
        if (resource_index(entry.key) != i || entry.name.empty() ||
            (entry.dependencies & ~ALL_RESOURCES))
            return plan;
    }
    ResourceMask remaining = ALL_RESOURCES;
    std::size_t count = 0;
    while (remaining) {
        auto before = remaining;
        // Stable tie-break for independent nodes, not a barrier in the scheduler.
        for (auto const& entry : std::views::reverse(graph)) {
            auto bit = resource_bit(entry.key);
            if ((remaining & bit) && !(remaining & entry.dependencies)) {
                plan.rank[resource_index(entry.key)] = count;
                plan.order[count++] = entry.key;
                remaining &= ~bit;
            }
        }
        if (remaining == before) {
            // Follow one unresolved edge per vertex, then discard the acyclic prefix.
            auto next = [&](ResourceMask bit) {
                auto deps = graph[std::countr_zero(bit)].dependencies & remaining;
                return deps & (0 - deps);
            };
            auto bit = remaining & (0 - remaining);
            for (auto i = graph.size(); i; --i)
                bit = next(bit);
            while (!(plan.cycle & bit)) {
                plan.cycle |= bit;
                bit = next(bit);
            }
            return plan;
        }
    }
    plan.valid = true;
    return plan;
}

inline constexpr auto RESOURCE_PLAN = plan_resources(RESOURCE_DESCRIPTORS);
static_assert(RESOURCE_PLAN.cycle == 0, "Catalog dependency cycle (ResourceKey mask)");
static_assert(RESOURCE_PLAN.valid, "Invalid or duplicate resource registration");
inline constexpr auto RESOURCE_ORDER = RESOURCE_PLAN.order;

// Runtime reads may add back-edges between lazy caches. A visited mask bounds
// propagation even when the observed graph isn't itself a construction DAG.
constexpr ResourceMask
affected_resources(ResourceMask changed,
                   std::array<ResourceMask, RESOURCE_COUNT> const& consumers) noexcept {
    auto pending = changed;
    while (pending) {
        auto next = consumers[std::countr_zero(pending)] & ~changed;
        pending = (pending & (pending - 1)) | next;
        changed |= next;
    }
    return changed;
}
inline constexpr auto RESOURCE_CONSUMERS = [] {
    std::array<ResourceMask, RESOURCE_COUNT> consumers{};
    for (auto const& entry : RESOURCE_DESCRIPTORS)
        for (auto deps = entry.dependencies; deps; deps &= deps - 1)
            consumers[std::countr_zero(deps)] |= resource_bit(entry.key);
    return consumers;
}();
}  // namespace Star

export module star.resource_graph;
export namespace Star {
using ::Star::ResourceDependencies;
using ::Star::ResourceInputs;
using ::Star::resource_catalog;
using ::Star::ResourceKey;
using ::Star::ResourceDescriptor;
using ::Star::ResourceMask;
using ::Star::ResourcePlan;
using ::Star::resource_index;
using ::Star::resource_bit;
using ::Star::plan_resources;
using ::Star::affected_resources;
using ::Star::RESOURCE_COUNT;
using ::Star::RESOURCE_KEY;
using ::Star::RESOURCE_DESCRIPTORS;
using ::Star::RESOURCE_REGISTRY;
using ::Star::RESOURCE_ORDER;
using ::Star::RESOURCE_PLAN;
using ::Star::RESOURCE_CONSUMERS;
using ::Star::ALL_RESOURCES;
}  // namespace Star
