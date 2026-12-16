import star.format;
import star.xx_hash;
import star.json;
import star.data_stream_extra;
import star.ordered_map;
import star.vector;
import star.game_types;
import star.color;
import star.bi_map;
import star.random;
import star.weighted_pool;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.strong_typedef;
import star.id_map;
import star.string;
import star.casting;
import star.net_compatibility;
import std;
import star.set;
import star.worker_pool;

import star.sector_array_2d;
import star.perlin;
import star.btree;
import star.lru_cache;
import star.data_stream_devices;
import star.btree_database;
import star.ordered_set;
import star.rpc_promise;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;

import star.lua_root;
import star.celestial_coordinate;
import star.sky_types;
import star.animation;
import star.particle;
import star.weather_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.celestial_types;
import star.uuid;
import star.warping;
import star.sky_parameters;
import star.system_world;
import star.collision_block;
import star.liquid_types;
import star.tile_damage;
import star.tile_sector_array;
import star.world_layout;
import star.collision_generator;
import star.world_tiles;
import star.item_descriptor;
import star.chat_types;
import star.tile_modification;
import star.damage_types;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.interaction_types;
import star.world_geometry;
import star.wiring;
import star.quest_descriptor;
import star.interactive_entity;
import star.tile_entity;
import star.inspectable_entity;
import star.plant;
import star.plant_database;
import star.biome_placement;
import star.versioning_database;
import star.world_storage;
import star.player_types;
import star.damage_manager;
import star.net_packets;
import star.system_world_client;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.content_runtime;
import star.player_universe_map;

import star.celestial_database;

import star.byte_array;
import star.algorithm;
namespace Star {

SystemWorldClient::SystemWorldClient(ConstructionKey, Root& root,
                                     std::shared_ptr<Clock const> universeClock,
                                     std::shared_ptr<CelestialDatabase> celestialDatabase,
                                     std::shared_ptr<PlayerUniverseMap> universeMap)
    : SystemWorld(root, std::move(universeClock), std::move(celestialDatabase)),
      universeMap_(std::move(universeMap)) {}

std::expected<std::shared_ptr<SystemWorldClient>, StarException>
SystemWorldClient::create(Root& root, std::shared_ptr<Clock const> universeClock,
                          std::shared_ptr<CelestialDatabase> celestialDatabase,
                          std::shared_ptr<PlayerUniverseMap> universeMap) {
    auto binding = root.content().pin();
    auto client =
        std::make_shared<SystemWorldClient>(ConstructionKey{}, root, std::move(universeClock),
                                            std::move(celestialDatabase), std::move(universeMap));
    auto initialized = client->initialize();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return client;
}

CelestialCoordinate SystemWorldClient::current_system() const {
    return CelestialCoordinate(systemLocation);
}

std::optional<Vec2F> SystemWorldClient::ship_position() const {
    if (ship_)
        return ship_->position();
    else
        return {};
}

SystemLocation SystemWorldClient::ship_location() const {
    if (ship_)
        return ship_->system_location();
    else
        return {};
}

SystemLocation SystemWorldClient::ship_destination() const {
    if (ship_)
        return ship_->destination();
    else
        return {};
}

// ship is flying if the system world is uninitialized or the ship doesn't have a location
bool SystemWorldClient::flying() const {
    return !ship_ || ship_->flying();
}

std::expected<void, StarException> SystemWorldClient::update(float dt) {
    auto binding = root().content().pin();
    if (!ship_)
        return {};
    auto updated = ship_->client_update(dt);
    if (!updated)
        return std::unexpected(std::move(updated.error()));
    if (auto mapped = update_ship_mapping_(ship_->system_location_ref_()); !mapped)
        return std::unexpected(std::move(mapped.error()));
    for (auto const& entry : clientShips_) {
        auto updated = entry.second->client_update(dt);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }
    for (auto const& entry : objects_) {
        auto updated = entry.second->client_update(dt);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }
    if (current_system().is_null()) {
        objects_.clear();
        clientShips_.clear();
        ship_.reset();
        systemLocation = Vec3I();
    } else if (auto slave = as<CelestialSlaveDatabase>(celestialDatabase)) {
        return slave->signal_system(current_system());
    }
    return {};
}

std::expected<void, StarException>
SystemWorldClient::update_ship_mapping_(SystemLocation const& location) {
    if (std::holds_alternative<Uuid>(location)) {
        auto const& uuid = std::get<Uuid>(location);
        auto entry = objects_.find_ref(uuid);
        if (!entry)
            return {};
        auto& object = *entry->get();
        CelestialCoordinate const system(systemLocation);
        if (!object.permanent())
            return universeMap_->add_mapped_object(system, uuid, object.name_ref_());
        auto parameters = object.mapped_parameters_();
        if (!parameters)
            return std::unexpected(std::move(parameters.error()));
        return universeMap_->add_mapped_object(system, uuid, object.name_ref_(),
                                               object.orbit_ref_(), parameters->get());
    }

    if (std::holds_alternative<CelestialCoordinate>(location) ||
        std::holds_alternative<CelestialOrbit>(location)) {
        auto const& coordinate = std::holds_alternative<CelestialCoordinate>(location)
                                     ? std::get<CelestialCoordinate>(location)
                                     : std::get<CelestialOrbit>(location).target;
        if (coordinate.is_planetary_body() || coordinate.is_satellite_body())
            return universeMap_->add_mapped_coordinate(coordinate);
    }
    return {};
}

std::expected<void, StarException> SystemWorldClient::synchronize_map() {
    CelestialCoordinate const system(systemLocation);
    if (auto mapped = universeMap_->add_mapped_coordinate(system); !mapped)
        return std::unexpected(std::move(mapped.error()));
    return universeMap_->filter_mapped_objects(system, [this](Uuid const& uuid) {
        return objects_.contains(uuid);
    });
}

std::expected<void, StarException>
SystemWorldClient::set_universe_map(std::shared_ptr<PlayerUniverseMap> universeMap) {
    auto previous = std::exchange(universeMap_, std::move(universeMap));
    auto synchronized = synchronize_map();
    if (!synchronized)
        universeMap_ = std::move(previous);
    return synchronized;
}

List<std::shared_ptr<SystemObject>> SystemWorldClient::objects() const {
    return objects_.values();
}

List<Uuid> SystemWorldClient::object_keys() const {
    return objects_.keys();
}

List<String> SystemWorldClient::object_uuid_hexes() const {
    List<String> result;
    result.reserve(objects_.size());
    for (auto const& uuid : objects_.key_view())
        result.push_back(uuid.hex());
    return result;
}

std::shared_ptr<SystemObject> SystemWorldClient::get_object(Uuid const& uuid) const {
    return objects_.maybe(uuid).value_or(std::shared_ptr<SystemObject>{});
}

List<String> SystemWorldClient::remote_ship_uuid_hexes() const {
    List<String> result;
    result.reserve(clientShips_.size());
    for (auto const& uuid : clientShips_.key_view())
        result.push_back(uuid.hex());
    return result;
}

std::shared_ptr<SystemClientShip> SystemWorldClient::get_ship(Uuid const& uuid) const {
    return clientShips_.maybe(uuid).value_or(std::shared_ptr<SystemClientShip>{});
}

Uuid SystemWorldClient::spawn_object(String typeName, std::optional<Vec2F> position,
                                     std::optional<Uuid> const& uuid, JsonObject overrides) {
    Uuid objectUuid = uuid.value_or(Uuid(this->root().random()));
    outgoingPackets_.push_back(
        std::make_shared<SystemObjectSpawnPacket>(std::move(typeName), objectUuid,
                                                  std::move(position), std::move(overrides)));
    return objectUuid;
}

std::expected<bool, StarException>
SystemWorldClient::handle_incoming_packet(std::shared_ptr<Packet> const& packet) {
    auto binding = root().content().pin();
    if (!packet)
        return false;
    auto const& incoming = *packet;
    switch (incoming.type()) {
        case PacketType::SystemWorldUpdate:
            {
                auto update = as_ref<SystemWorldUpdatePacket>(incoming);
                if (!update)
                    return false;
                for (auto const& [uuid, state] : update->get().shipUpdates) {
                    auto ship = ship_ && uuid == ship_->uuid() ? std::optional{std::ref(ship_)}
                                                               : clientShips_.find_ref(uuid);
                    if (!ship)
                        return std::unexpected(
                            StarPacketException::format("System update references missing ship {}",
                                                        uuid.hex()));
                    if (auto updated = ship->get()->read_net_state(state, SYSTEM_WORLD_TIME_STEP);
                        !updated)
                        return std::unexpected(std::move(updated.error()));
                }
                for (auto const& [uuid, state] : update->get().objectUpdates) {
                    auto object = objects_.find_ref(uuid);
                    if (!object)
                        return std::unexpected(
                            StarPacketException::
                                format("System update references missing object {}", uuid.hex()));
                    if (auto updated = object->get()->read_net_state(state, SYSTEM_WORLD_TIME_STEP);
                        !updated)
                        return std::unexpected(std::move(updated.error()));
                }
                return true;
            }
        case PacketType::SystemObjectCreate:
            if (auto created = as_ref<SystemObjectCreatePacket>(incoming))
                return load_object_store_(created->get().objectStore.span()).transform([] {
                    return true;
                });
            return false;
        case PacketType::SystemObjectDestroy:
            if (auto destroyed = as_ref<SystemObjectDestroyPacket>(incoming)) {
                auto const& uuid = destroyed->get().objectUuid;
                objects_.remove(uuid);
                return universeMap_->remove_mapped_object(current_system(), uuid).transform([] {
                    return true;
                });
            }
            return false;
        case PacketType::SystemShipCreate:
            if (auto created = as_ref<SystemShipCreatePacket>(incoming))
                return load_ship_store_(created->get().shipStore.span()).transform([] {
                    return true;
                });
            return false;
        case PacketType::SystemShipDestroy:
            if (auto destroyed = as_ref<SystemShipDestroyPacket>(incoming)) {
                clientShips_.remove(destroyed->get().shipUuid);
                return true;
            }
            return false;
        case PacketType::SystemWorldStart:
            {
                auto started = as_ref<SystemWorldStartPacket>(incoming);
                if (!started)
                    return false;
                auto const& start = started->get();
                objects_.clear();
                clientShips_.clear();
                systemLocation = start.location;
                for (auto const& store : start.objectStores) {
                    if (auto loaded = load_object_store_(store.span()); !loaded)
                        return std::unexpected(std::move(loaded.error()));
                }
                for (auto const& store : start.shipStores) {
                    if (auto loaded = load_ship_store_(store.span()); !loaded)
                        return std::unexpected(std::move(loaded.error()));
                }
                auto ship = SystemClientShip::create(*this, start.clientShip.first,
                                                     start.clientShip.second);
                if (!ship)
                    return std::unexpected(std::move(ship.error()));
                ship_ = std::move(*ship);
                return synchronize_map().transform([] { return true; });
            }
        default:
            return false;
    }
}

List<std::shared_ptr<Packet>> SystemWorldClient::pull_outgoing_packets() {
    return std::exchange(outgoingPackets_, {});
}

std::expected<void, StarException>
SystemWorldClient::load_object_store_(std::span<char const> netStore) {
    DataStreamReader ds{netStore};
    auto uuid = ds.read<Uuid>();
    if (!uuid)
        return std::unexpected(std::move(uuid.error()));
    auto name = ds.read<String>();
    if (!name)
        return std::unexpected(std::move(name.error()));
    auto config = system_object_config(*name, *uuid);
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto position = ds.read<Vec2F>();
    if (!position)
        return std::unexpected(std::move(position.error()));
    auto parameters = ds.read<JsonObject>();
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    auto object =
        SystemObject::create(root(), std::move(*config), *uuid, *position, std::move(*parameters));
    if (!object)
        return std::unexpected(std::move(object.error()));
    objects_.set(std::move(*uuid), std::move(*object));
    return {};
}

std::expected<void, StarException>
SystemWorldClient::load_ship_store_(std::span<char const> netStore) {
    DataStreamReader ds{netStore};
    auto uuid = ds.read<Uuid>();
    if (!uuid)
        return std::unexpected(std::move(uuid.error()));
    auto location = ds.read<SystemLocation>();
    if (!location)
        return std::unexpected(std::move(location.error()));
    auto ship = SystemClientShip::create(*this, *uuid, *location);
    if (!ship)
        return std::unexpected(std::move(ship.error()));
    clientShips_.set(std::move(*uuid), std::move(*ship));
    return {};
}

}  // namespace Star
