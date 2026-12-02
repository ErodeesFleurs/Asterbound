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
    if (!ENTITY_TYPE_NAMES)
        return std::unexpected(ENTITY_TYPE_NAMES.error());
    auto name = ENTITY_TYPE_NAMES->get_right(type);
    if (!name)
        return std::unexpected(std::move(name.error()));
    return std::unexpected<StarException>(EntityFactoryException::format(message, name->get()));
}
}  // namespace

std::expected<EnumMap<EntityType>, StarException> const EntityFactory::ENTITY_STORAGE_IDENTIFIERS =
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
    factory->playerFactory_ = std::move(*player);
    auto monster = root.monster_database();
    if (!monster)
        return std::unexpected(std::move(monster.error()));
    factory->monsterDatabase_ = std::move(*monster);
    auto object = root.object_database();
    if (!object)
        return std::unexpected(std::move(object.error()));
    factory->objectDatabase_ = std::move(*object);
    auto projectile = root.projectile_database();
    if (!projectile)
        return std::unexpected(std::move(projectile.error()));
    factory->projectileDatabase_ = std::move(*projectile);
    auto npc = root.npc_database();
    if (!npc)
        return std::unexpected(std::move(npc.error()));
    factory->npcDatabase_ = std::move(*npc);
    auto vehicle = root.vehicle_database();
    if (!vehicle)
        return std::unexpected(std::move(vehicle.error()));
    factory->vehicleDatabase_ = std::move(*vehicle);
    auto versioning = root.versioning_database();
    if (!versioning)
        return std::unexpected(std::move(versioning.error()));
    factory->versioningDatabase_ = std::move(*versioning);
    return factory;
}

std::expected<ByteArray, StarException>
EntityFactory::net_store_entity(std::shared_ptr<Entity> const& entity,
                                NetCompatibilityRules rules) const {
    std::unique_lock locker(mutex_, std::defer_lock);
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
                return vehicleDatabase_->net_store(vehicle->get(), rules);
            }
        default:
            return unsupported_entity_type(type,
                                           "Don't know how to make net store for entity type '{}'");
    }
}

std::expected<std::shared_ptr<Entity>, StarException>
EntityFactory::net_load_entity(EntityType type, ByteArray const& netStore,
                               NetCompatibilityRules rules) const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);

    switch (type) {
        case EntityType::Player:
            return playerFactory_->net_load_player(netStore, rules);
        case EntityType::Monster:
            return monsterDatabase_->net_load_monster(netStore, rules);
        case EntityType::Object:
            return objectDatabase_->net_load_object(netStore, rules);
        case EntityType::Plant:
            return Plant::create(root_, netStore, rules);
        case EntityType::PlantDrop:
            return PlantDrop::create(root_, netStore, rules);
        case EntityType::Projectile:
            return projectileDatabase_->net_load_projectile(netStore, rules);
        case EntityType::ItemDrop:
            return ItemDrop::create(root_, netStore, rules);
        case EntityType::Npc:
            return npcDatabase_->net_load_npc(netStore, rules);
        case EntityType::Stagehand:
            return Stagehand::create(root_, netStore, rules);
        case EntityType::Vehicle:
            return vehicleDatabase_->net_load(netStore, rules);
        default:
            return unsupported_entity_type(type, "Don't know how to create entity type '{}' from "
                                                 "net store");
    }
}

std::expected<Json, StarException>
EntityFactory::disk_store_entity(std::shared_ptr<Entity> const& entity) const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    return disk_store_entity_locked_(entity);
}

std::expected<Json, StarException>
EntityFactory::disk_store_entity_locked_(std::shared_ptr<Entity> const& entity) const {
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
                return vehicleDatabase_->disk_store(vehicle->get());
            }
        default:
            return unsupported_entity_type(type, "Don't know how to make disk store for entity "
                                                 "type '{}'");
    }
}

std::expected<std::shared_ptr<Entity>, StarException>
EntityFactory::disk_load_entity(EntityType type, Json const& diskStore) const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    return disk_load_entity_locked_(type, diskStore);
}

std::expected<std::shared_ptr<Entity>, StarException>
EntityFactory::disk_load_entity_locked_(EntityType type, Json const& diskStore) const {
    switch (type) {
        case EntityType::Player:
            return playerFactory_->disk_load_player(diskStore);
        case EntityType::Monster:
            return monsterDatabase_->disk_load_monster(diskStore);
        case EntityType::Object:
            return objectDatabase_->disk_load_object(diskStore);
        case EntityType::Plant:
            return Plant::create(root_, diskStore);
        case EntityType::ItemDrop:
            return ItemDrop::create(root_, diskStore);
        case EntityType::Npc:
            return npcDatabase_->disk_load_npc(diskStore);
        case EntityType::Stagehand:
            return Stagehand::create(root_, diskStore);
        case EntityType::Vehicle:
            return vehicleDatabase_->disk_load(diskStore);
        default:
            return unsupported_entity_type(type, "Don't know how to create entity type '{}' from "
                                                 "disk store");
    }
}

std::expected<Json, StarException>
EntityFactory::load_versioned_json(VersionedJson const& versionedJson,
                                   EntityType expectedType) const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (!ENTITY_STORAGE_IDENTIFIERS)
        return std::unexpected(ENTITY_STORAGE_IDENTIFIERS.error());
    auto identifier = ENTITY_STORAGE_IDENTIFIERS->get_right(expectedType);
    if (!identifier)
        return std::unexpected(std::move(identifier.error()));
    return versioningDatabase_->load_versioned_json(versionedJson, identifier->get());
}

std::expected<VersionedJson, StarException>
EntityFactory::store_versioned_json(EntityType type, Json const& store) const {
    // This only wraps caller-owned JSON; the versioning database locks its own lookup.
    if (!ENTITY_STORAGE_IDENTIFIERS)
        return std::unexpected(ENTITY_STORAGE_IDENTIFIERS.error());
    auto identifier = ENTITY_STORAGE_IDENTIFIERS->get_right(type);
    if (!identifier)
        return std::unexpected(std::move(identifier.error()));
    return versioningDatabase_->make_current_versioned_json(identifier->get(), store);
}

std::expected<std::shared_ptr<Entity>, StarException>
EntityFactory::load_versioned_entity(VersionedJson const& versionedJson) const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    if (!ENTITY_STORAGE_IDENTIFIERS)
        return std::unexpected(ENTITY_STORAGE_IDENTIFIERS.error());
    auto type = ENTITY_STORAGE_IDENTIFIERS->get_left(versionedJson.identifier);
    if (!type)
        return std::unexpected(std::move(type.error()));
    auto store = versioningDatabase_->load_versioned_json(versionedJson, versionedJson.identifier);
    if (!store)
        return std::unexpected(std::move(store.error()));
    return disk_load_entity_locked_(type->get(), *store);
}

std::expected<VersionedJson, StarException>
EntityFactory::store_versioned_entity(std::shared_ptr<Entity> const& entity) const {
    std::unique_lock locker(mutex_, std::defer_lock);
    lock_with_diagnostics(locker);
    auto store = disk_store_entity_locked_(entity);
    if (!store)
        return std::unexpected(std::move(store.error()));
    return store_versioned_json(entity->entity_type(), *store);
}

}  // namespace Star
