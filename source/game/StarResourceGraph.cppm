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

namespace resource_detail {
template <typename T>
struct Entry {
    ResourceDescriptor descriptor;
};

template <typename... T>
struct Registry {
    std::tuple<Entry<T>...> entries;
    consteval explicit Registry(Entry<T>... descriptions) : entries(descriptions...) {}
    template <typename Database>
    consteval ResourceKey key() const {
        if constexpr (std::same_as<Database, Assets>)
            return ResourceKey::Assets;
        else if constexpr (std::same_as<Database, Configuration>)
            return ResourceKey::Configuration;
        else
            return std::get<Entry<Database>>(entries).descriptor.key;
    }
    template <template <typename> class Slot>
    using Storage = std::tuple<Slot<T>...>;
    consteval auto descriptors() const {
        static_assert(sizeof...(T) + 2 == RESOURCE_COUNT);
        std::array<ResourceDescriptor, RESOURCE_COUNT> result{};
        result[0] = {ResourceKey::Configuration, "Configuration", 0};
        result[1] = {ResourceKey::Assets, "Assets", resource_bit(ResourceKey::Configuration)};
        ((result[resource_index(key<T>())] = std::get<Entry<T>>(entries).descriptor), ...);
        return result;
    }
};

template <typename T, typename... Keys>
requires(std::same_as<Keys, ResourceKey> && ...)
consteval Entry<T> catalog(ResourceKey key, std::string_view name, Keys... deps) {
    return {{key, name, (resource_bit(ResourceKey::Assets) | ... | resource_bit(deps))}};
}
}  // namespace resource_detail

// One registration controls the slot type, factory dispatch, startup and retirement.
// Only construction prerequisites go here; runtime/cache reads are tracked separately.
inline constexpr auto RESOURCE_REGISTRY = [] consteval {
    using resource_detail::catalog;
    using K = ResourceKey;
    return resource_detail::
        Registry(catalog<class EntityFactory>(K::EntityFactory, "EntityFactory", K::PlayerFactory,
                                              K::MonsterDatabase, K::ObjectDatabase,
                                              K::ProjectileDatabase, K::NpcDatabase,
                                              K::VehicleDatabase, K::VersioningDatabase),
                 catalog<class SpeciesDatabase>(K::SpeciesDatabase, "SpeciesDatabase"),
                 catalog<class ItemDatabase>(K::ItemDatabase, "ItemDatabase", K::ObjectDatabase,
                                             K::CodexDatabase, K::MaterialDatabase,
                                             K::ImageMetadataDatabase),
                 catalog<class ObjectDatabase>(K::ObjectDatabase, "ObjectDatabase"),
                 catalog<class PlayerFactory>(K::PlayerFactory, "PlayerFactory"),
                 catalog<class NpcDatabase>(K::NpcDatabase, "NpcDatabase"),
                 catalog<class StagehandDatabase>(K::StagehandDatabase, "StagehandDatabase"),
                 catalog<class VehicleDatabase>(K::VehicleDatabase, "VehicleDatabase"),
                 catalog<class MonsterDatabase>(K::MonsterDatabase, "MonsterDatabase"),
                 catalog<class PlantDatabase>(K::PlantDatabase, "PlantDatabase"),
                 catalog<class ProjectileDatabase>(K::ProjectileDatabase, "ProjectileDatabase"),
                 catalog<class BiomeDatabase>(K::BiomeDatabase, "BiomeDatabase"),
                 catalog<class DungeonDefinitions>(K::DungeonDefinitions, "DungeonDefinitions"),
                 catalog<class TilesetDatabase>(K::TilesetDatabase, "TilesetDatabase"),
                 catalog<class StatisticsDatabase>(K::StatisticsDatabase, "StatisticsDatabase"),
                 catalog<class LiquidsDatabase>(K::LiquidsDatabase, "LiquidsDatabase",
                                                K::MaterialDatabase),
                 catalog<class MaterialDatabase>(K::MaterialDatabase, "MaterialDatabase",
                                                 K::ParticleDatabase, K::ImageMetadataDatabase),
                 catalog<class DamageDatabase>(K::DamageDatabase, "DamageDatabase"),
                 catalog<class EffectSourceDatabase>(K::EffectSourceDatabase,
                                                     "EffectSourceDatabase"),
                 catalog<class StatusEffectDatabase>(K::StatusEffectDatabase,
                                                     "StatusEffectDatabase"),
                 catalog<class TreasureDatabase>(K::TreasureDatabase, "TreasureDatabase"),
                 catalog<class CodexDatabase>(K::CodexDatabase, "CodexDatabase"),
                 catalog<class BehaviorDatabase>(K::BehaviorDatabase, "BehaviorDatabase"),
                 catalog<class TechDatabase>(K::TechDatabase, "TechDatabase"),
                 catalog<class AiDatabase>(K::AiDatabase, "AiDatabase"),
                 catalog<class QuestTemplateDatabase>(K::QuestTemplateDatabase,
                                                      "QuestTemplateDatabase"),
                 catalog<class EmoteProcessor>(K::EmoteProcessor, "EmoteProcessor"),
                 catalog<class TerrainDatabase>(K::TerrainDatabase, "TerrainDatabase"),
                 catalog<class ParticleDatabase>(K::ParticleDatabase, "ParticleDatabase"),
                 catalog<class VersioningDatabase>(K::VersioningDatabase, "VersioningDatabase"),
                 catalog<class FunctionDatabase>(K::FunctionDatabase, "FunctionDatabase"),
                 catalog<class ImageMetadataDatabase>(K::ImageMetadataDatabase,
                                                      "ImageMetadataDatabase"),
                 catalog<class TenantDatabase>(K::TenantDatabase, "TenantDatabase"),
                 catalog<class PatternedNameGenerator>(K::PatternedNameGenerator, "NameGenerator"),
                 catalog<class DanceDatabase>(K::DanceDatabase, "DanceDatabase"),
                 catalog<class SpawnTypeDatabase>(K::SpawnTypeDatabase, "SpawnTypeDatabase"),
                 catalog<class RadioMessageDatabase>(K::RadioMessageDatabase,
                                                     "RadioMessageDatabase"),
                 catalog<class CollectionDatabase>(K::CollectionDatabase, "CollectionDatabase"));
}();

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
