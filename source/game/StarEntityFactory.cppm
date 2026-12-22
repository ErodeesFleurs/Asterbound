module;
import std;
import star.format;
import star.json;
import star.bi_map;

import star.entity;
import star.resource_graph;

import star.net_compatibility;
import star.byte_array;
namespace Star {

struct VersionedJson;
class Root;
class VehicleDatabase;
class VersioningDatabase;
class PlayerFactory;
class MonsterDatabase;
class ObjectDatabase;
class ProjectileDatabase;
class NpcDatabase;

struct EntityFactoryExceptionTag {
    static constexpr std::string_view name() {
        return "EntityFactoryException";
    }
};
using EntityFactoryException = StarError<EntityFactoryExceptionTag, StarException>;

class EntityFactory {
public:
    [[nodiscard]] static std::expected<std::shared_ptr<EntityFactory>, StarException>
    create(ResourceInputs<EntityFactory> const& inputs, Root& root);

    [[nodiscard]] std::expected<ByteArray, StarException>
    net_store_entity(std::shared_ptr<Entity> const& entity, NetCompatibilityRules rules = {}) const;
    [[nodiscard]] std::expected<std::shared_ptr<Entity>, StarException>
    net_load_entity(EntityType type, ByteArray const& netStore, NetCompatibilityRules rules = {},
                    EntityDiagnosticBinding binding = {}) const;

    [[nodiscard]] std::expected<Json, StarException>
    disk_store_entity(std::shared_ptr<Entity> const& entity) const;
    [[nodiscard]] std::expected<std::shared_ptr<Entity>, StarException>
    disk_load_entity(EntityType type, Json const& diskStore) const;

    [[nodiscard]] std::expected<Json, StarException>
    load_versioned_json(VersionedJson const& versionedJson, EntityType expectedType) const;
    [[nodiscard]] std::expected<VersionedJson, StarException>
    store_versioned_json(EntityType type, Json const& store) const;

    // Versioned loads retain the database's migration and recovery policy.
    [[nodiscard]] std::expected<std::shared_ptr<Entity>, StarException>
    load_versioned_entity(VersionedJson const& versionedJson) const;
    [[nodiscard]] std::expected<VersionedJson, StarException>
    store_versioned_entity(std::shared_ptr<Entity> const& entity) const;
private:
    EntityFactory(ResourceInputs<EntityFactory> const& inputs, Root& root);
    std::expected<std::shared_ptr<Entity>, StarException>
    net_load_entity_locked_(EntityType type, ByteArray const& netStore,
                            NetCompatibilityRules rules) const;
    std::expected<Json, StarException>
    disk_store_entity_locked_(std::shared_ptr<Entity> const& entity) const;
    std::expected<std::shared_ptr<Entity>, StarException>
    disk_load_entity_locked_(EntityType type, Json const& diskStore) const;
    Root& root_;
    static inline constexpr auto ENTITY_STORAGE_IDENTIFIERS =
        sorted_enum_names(std::to_array<std::pair<EntityType, std::string_view>>({
            {EntityType::Player, "PlayerEntity"},
            {EntityType::Monster, "MonsterEntity"},
            {EntityType::Object, "ObjectEntity"},
            {EntityType::ItemDrop, "ItemDropEntity"},
            {EntityType::Projectile, "ProjectileEntity"},
            {EntityType::Plant, "PlantEntity"},
            {EntityType::PlantDrop, "PlantDropEntity"},
            {EntityType::Npc, "NpcEntity"},
            {EntityType::Stagehand, "StagehandEntity"},
            {EntityType::Vehicle, "VehicleEntity"},
        }));

    mutable std::recursive_mutex mutex_;

    std::shared_ptr<PlayerFactory const> playerFactory_;
    std::shared_ptr<MonsterDatabase const> monsterDatabase_;
    std::shared_ptr<ObjectDatabase const> objectDatabase_;
    std::shared_ptr<ProjectileDatabase const> projectileDatabase_;
    std::shared_ptr<NpcDatabase const> npcDatabase_;
    std::shared_ptr<VehicleDatabase const> vehicleDatabase_;
    std::shared_ptr<VersioningDatabase const> versioningDatabase_;
};

}  // namespace Star

export module star.entity_factory;

export namespace Star {
using ::Star::VersionedJson;
using ::Star::VehicleDatabase;
using ::Star::VersioningDatabase;
using ::Star::PlayerFactory;
using ::Star::MonsterDatabase;
using ::Star::ObjectDatabase;
using ::Star::ProjectileDatabase;
using ::Star::NpcDatabase;
using ::Star::EntityFactory;
using ::Star::EntityFactoryExceptionTag;
using ::Star::EntityFactoryException;
}  // namespace Star
