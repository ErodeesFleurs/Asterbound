import std;
import star.bi_map;
import star.byte_array;
import star.casting;
import star.format;
import star.json;
import star.net_compatibility;
import star.string;
import star.thread;

import star.entity;
import star.entity_factory;
import star.item_drop;
import star.monster;
import star.monster_database;
import star.npc;
import star.npc_database;
import star.object;
import star.object_database;
import star.plant;
import star.plant_drop;
import star.player;
import star.player_factory;
import star.projectile;
import star.projectile_database;
import star.root;
import star.stagehand;
import star.vehicle;
import star.vehicle_database;
import star.versioning_database;

namespace Star {
namespace {
template <typename T>
concept net_storable_entity =
    std::derived_from<T, Entity> && requires(T& entity, NetCompatibilityRules rules) {
        { entity.net_store(rules) } -> std::same_as<std::expected<ByteArray, StarException>>;
    };

template <typename T>
concept disk_storable_entity = std::derived_from<T, Entity> && requires(T& entity) {
    { entity.disk_store() } -> std::same_as<std::expected<Json, StarException>>;
};

std::unexpected<StarException> unsupported_entity_type(EntityType type,
                                                       std::format_string<String> message) {
    if (!EntityTypeNames)
        return std::unexpected(EntityTypeNames.error());
    auto name = EntityTypeNames->get_right(type);
    if (!name)
        return std::unexpected(std::move(name.error()));
    return std::unexpected<StarException>(EntityFactoryException::format(message, name->get()));
}
}  // namespace

std::expected<EnumMap<EntityType>, StarException> const EntityFactory::entity_storage_identifiers =
    EnumMap<EntityType>::create({{EntityType::Player, "PlayerEntity"},
                                 {EntityType::Monster, "MonsterEntity"},
                                 {EntityType::Object, "ObjectEntity"},
                                 {EntityType::ItemDrop, "ItemDropEntity"},
                                 {EntityType::Projectile, "ProjectileEntity"},
                                 {EntityType::Plant, "PlantEntity"},
                                 {EntityType::PlantDrop, "PlantDropEntity"},
                                 {EntityType::Npc, "NpcEntity"},
                                 {EntityType::Stagehand, "StagehandEntity"},
                                 {EntityType::Vehicle, "VehicleEntity"}});

std::expected<std::shared_ptr<EntityFactory>, StarException> EntityFactory::create(Root& root) {
    struct MakeShared final : EntityFactory {
        explicit MakeShared(Root& root) : EntityFactory(root) {}
    };
    auto factory = std::make_shared<MakeShared>(root);
    auto player = root.player_factory();
    if (!player)
        return std::unexpected(std::move(player.error()));
    factory->m_player_factory = std::move(*player);
    auto monster = root.monster_database();
    if (!monster)
        return std::unexpected(std::move(monster.error()));
    factory->m_monster_database = std::move(*monster);
    auto object = root.object_database();
    if (!object)
        return std::unexpected(std::move(object.error()));
    factory->m_object_database = std::move(*object);
    auto projectile = root.projectile_database();
    if (!projectile)
        return std::unexpected(std::move(projectile.error()));
    factory->m_projectile_database = std::move(*projectile);
    auto npc = root.npc_database();
    if (!npc)
        return std::unexpected(std::move(npc.error()));
    factory->m_npc_database = std::move(*npc);
    auto vehicle = root.vehicleDatabase();
    if (!vehicle)
        return std::unexpected(std::move(vehicle.error()));
    factory->m_vehicle_database = std::move(*vehicle);
    auto versioning = root.versioningDatabase();
    if (!versioning)
        return std::unexpected(std::move(versioning.error()));
    factory->m_versioning_database = std::move(*versioning);
    return factory;
}

std::expected<ByteArray, StarException>
EntityFactory::net_store_entity(std::shared_ptr<Entity> const& entity,
                                NetCompatibilityRules rules) const {
    std::unique_lock locker(m_mutex, std::defer_lock);
    lock_with_diagnostics(locker);

    if (!entity)
        return std::unexpected(
            EntityFactoryException::format("Cannot make net store for a null entity"));
    auto type = entity->entity_type();
    auto store = [&]<net_storable_entity T>() -> std::expected<ByteArray, StarException> {
        auto typed = convert_ref<T>(*entity);
        if (!typed)
            return std::unexpected(std::move(typed.error()));
        return typed->get().net_store(rules);
    };
    switch (type) {
        case EntityType::Player:
            return store.template operator()<Player>();
        case EntityType::Monster:
            return store.template operator()<Monster>();
        case EntityType::Object:
            return store.template operator()<Object>();
        case EntityType::Plant:
            return store.template operator()<Plant>();
        case EntityType::PlantDrop:
            return store.template operator()<PlantDrop>();
        case EntityType::Projectile:
            return store.template operator()<Projectile>();
        case EntityType::ItemDrop:
            return store.template operator()<ItemDrop>();
        case EntityType::Npc:
            return store.template operator()<Npc>();
        case EntityType::Stagehand:
            return store.template operator()<Stagehand>();
        case EntityType::Vehicle:
            {
                auto vehicle = convert_ref<Vehicle>(*entity);
                if (!vehicle)
                    return std::unexpected(std::move(vehicle.error()));
                return m_vehicle_database->net_store(vehicle->get(), rules);
            }
        default:
            return unsupported_entity_type(type,
                                           "Don't know how to make net store for entity type '{}'");
    }
}

std::expected<std::shared_ptr<Entity>, StarException>
EntityFactory::net_load_entity(EntityType type, ByteArray const& net_store,
                               NetCompatibilityRules rules) const {
    std::unique_lock locker(m_mutex, std::defer_lock);
    lock_with_diagnostics(locker);

    switch (type) {
        case EntityType::Player:
            return m_player_factory->net_load_player(net_store, rules);
        case EntityType::Monster:
            return m_monster_database->net_load_monster(net_store, rules);
        case EntityType::Object:
            return m_object_database->net_load_object(net_store, rules);
        case EntityType::Plant:
            return Plant::create(m_root, net_store, rules);
        case EntityType::PlantDrop:
            return PlantDrop::create(m_root, net_store, rules);
        case EntityType::Projectile:
            return m_projectile_database->net_load_projectile(net_store, rules);
        case EntityType::ItemDrop:
            return ItemDrop::create(m_root, net_store, rules);
        case EntityType::Npc:
            return m_npc_database->net_load_npc(net_store, rules);
        case EntityType::Stagehand:
            return Stagehand::create(m_root, net_store, rules);
        case EntityType::Vehicle:
            return m_vehicle_database->net_load(net_store, rules);
        default:
            return unsupported_entity_type(type, "Don't know how to create entity type '{}' from "
                                                 "net store");
    }
}

std::expected<Json, StarException>
EntityFactory::disk_store_entity(std::shared_ptr<Entity> const& entity) const {
    std::unique_lock locker(m_mutex, std::defer_lock);
    lock_with_diagnostics(locker);
    return disk_store_entity_locked(entity);
}

std::expected<Json, StarException>
EntityFactory::disk_store_entity_locked(std::shared_ptr<Entity> const& entity) const {
    if (!entity)
        return std::unexpected(
            EntityFactoryException::format("Cannot make disk store for a null entity"));
    auto type = entity->entity_type();
    auto store = [&]<disk_storable_entity T>() -> std::expected<Json, StarException> {
        auto typed = convert_ref<T>(*entity);
        if (!typed)
            return std::unexpected(std::move(typed.error()));
        return typed->get().disk_store();
    };
    switch (type) {
        case EntityType::Player:
            return store.template operator()<Player>();
        case EntityType::Monster:
            return store.template operator()<Monster>();
        case EntityType::Object:
            return store.template operator()<Object>();
        case EntityType::Plant:
            return store.template operator()<Plant>();
        case EntityType::ItemDrop:
            return store.template operator()<ItemDrop>();
        case EntityType::Npc:
            return store.template operator()<Npc>();
        case EntityType::Stagehand:
            return store.template operator()<Stagehand>();
        case EntityType::Vehicle:
            {
                auto vehicle = convert_ref<Vehicle>(*entity);
                if (!vehicle)
                    return std::unexpected(std::move(vehicle.error()));
                return m_vehicle_database->disk_store(vehicle->get());
            }
        default:
            return unsupported_entity_type(type, "Don't know how to make disk store for entity "
                                                 "type '{}'");
    }
}

std::expected<std::shared_ptr<Entity>, StarException>
EntityFactory::disk_load_entity(EntityType type, Json const& disk_store) const {
    std::unique_lock locker(m_mutex, std::defer_lock);
    lock_with_diagnostics(locker);
    return disk_load_entity_locked(type, disk_store);
}

std::expected<std::shared_ptr<Entity>, StarException>
EntityFactory::disk_load_entity_locked(EntityType type, Json const& disk_store) const {
    switch (type) {
        case EntityType::Player:
            return m_player_factory->disk_load_player(disk_store);
        case EntityType::Monster:
            return m_monster_database->disk_load_monster(disk_store);
        case EntityType::Object:
            return m_object_database->disk_load_object(disk_store);
        case EntityType::Plant:
            return Plant::create(m_root, disk_store);
        case EntityType::ItemDrop:
            return ItemDrop::create(m_root, disk_store);
        case EntityType::Npc:
            return m_npc_database->disk_load_npc(disk_store);
        case EntityType::Stagehand:
            return Stagehand::create(m_root, disk_store);
        case EntityType::Vehicle:
            return m_vehicle_database->disk_load(disk_store);
        default:
            return unsupported_entity_type(type, "Don't know how to create entity type '{}' from "
                                                 "disk store");
    }
}

std::expected<Json, StarException>
EntityFactory::load_versioned_json(VersionedJson const& versioned_json,
                                   EntityType expected_type) const {
    std::unique_lock locker(m_mutex, std::defer_lock);
    lock_with_diagnostics(locker);
    if (!entity_storage_identifiers)
        return std::unexpected(entity_storage_identifiers.error());
    auto identifier = entity_storage_identifiers->get_right(expected_type);
    if (!identifier)
        return std::unexpected(std::move(identifier.error()));
    return m_versioning_database->loadVersionedJson(versioned_json, identifier->get());
}

std::expected<VersionedJson, StarException>
EntityFactory::store_versioned_json(EntityType type, Json const& store) const {
    // This only wraps caller-owned JSON; the versioning database locks its own lookup.
    if (!entity_storage_identifiers)
        return std::unexpected(entity_storage_identifiers.error());
    auto identifier = entity_storage_identifiers->get_right(type);
    if (!identifier)
        return std::unexpected(std::move(identifier.error()));
    return m_versioning_database->makeCurrentVersionedJson(identifier->get(), store);
}

std::expected<std::shared_ptr<Entity>, StarException>
EntityFactory::load_versioned_entity(VersionedJson const& versioned_json) const {
    std::unique_lock locker(m_mutex, std::defer_lock);
    lock_with_diagnostics(locker);
    if (!entity_storage_identifiers)
        return std::unexpected(entity_storage_identifiers.error());
    auto type = entity_storage_identifiers->get_left(versioned_json.identifier);
    if (!type)
        return std::unexpected(std::move(type.error()));
    auto store =
        m_versioning_database->loadVersionedJson(versioned_json, versioned_json.identifier);
    if (!store)
        return std::unexpected(std::move(store.error()));
    return disk_load_entity_locked(type->get(), *store);
}

std::expected<VersionedJson, StarException>
EntityFactory::store_versioned_entity(std::shared_ptr<Entity> const& entity) const {
    std::unique_lock locker(m_mutex, std::defer_lock);
    lock_with_diagnostics(locker);
    auto store = disk_store_entity_locked(entity);
    if (!store)
        return std::unexpected(std::move(store.error()));
    return store_versioned_json(entity->entity_type(), *store);
}

}  // namespace Star
