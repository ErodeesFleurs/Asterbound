import star.json;
import star.json_codec;
import star.xx_hash;
import star.json_extra;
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
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import star.string;
import star.map;
import star.format;
import star.id_map;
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
import star.math_common;

import star.system_world_server;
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
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.content_runtime;
import star.celestial_graphics;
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
import star.lua_root;
import star.versioning_database;
import star.world_storage;
import star.player_types;
import star.damage_manager;
import star.net_packets;

import star.celestial_database;

import star.byte_array;
import star.static_random;
import star.algorithm;
namespace Star {
namespace {
// The general pool codec permits null, but generation requires both arrays.
template <typename T>
std::expected<WeightedPool<T>, StarException> required_object_pool(Json const& source,
                                                                   auto const& key) {
    auto value = source.get(key);
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (auto array = value->array_ref(); !array)
        return std::unexpected(std::move(array.error()));
    return value->template as<WeightedPool<T>>();
}
}  // namespace

SystemWorldServer::SystemWorldServer(Root& root, std::shared_ptr<Clock const> universeClock,
                                     std::shared_ptr<CelestialDatabase> celestialDatabase)
    : SystemWorld(root, std::move(universeClock), std::move(celestialDatabase)),
      lastSpawn_(0),
      objectSpawnTime_(0) {}

std::expected<std::shared_ptr<SystemWorldServer>, StarException>
SystemWorldServer::create(Root& root, Vec3I location, std::shared_ptr<Clock const> universeClock,
                          std::shared_ptr<CelestialDatabase> celestialDatabase) {
    auto binding = root.content().pin();
    auto server = std::shared_ptr<SystemWorldServer>(
        new SystemWorldServer(root, std::move(universeClock), std::move(celestialDatabase)));
    auto initialized = server->initialize();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    server->systemLocation = std::move(location);
    auto placed = server->place_initial_objects_(binding.snapshot());
    if (!placed)
        return std::unexpected(std::move(placed.error()));
    server->lastSpawn_ = server->time() - server->system_config().objectSpawnCycle;
    auto interval = root.random().uniform_float(server->system_config().objectSpawnInterval[0],
                                                server->system_config().objectSpawnInterval[1]);
    if (!interval)
        return std::unexpected(std::move(interval.error()));
    server->objectSpawnTime_ = *interval;
    auto spawned = server->spawn_objects_(binding.snapshot());
    if (!spawned)
        return std::unexpected(std::move(spawned.error()));
    return server;
}

std::expected<std::shared_ptr<SystemWorldServer>, StarException>
SystemWorldServer::create(Root& root, Json const& diskStore,
                          std::shared_ptr<Clock const> universeClock,
                          std::shared_ptr<CelestialDatabase> celestialDatabase) {
    auto binding = root.content().pin();
    auto server = std::shared_ptr<SystemWorldServer>(
        new SystemWorldServer(root, std::move(universeClock), std::move(celestialDatabase)));
    auto initialized = server->initialize();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto location = diskStore.get<Vec3I>("location");
    if (!location)
        return std::unexpected(std::move(location.error()));
    server->systemLocation = *location;
    auto objects = diskStore.get<JsonArray>("objects");
    if (!objects)
        return std::unexpected(std::move(objects.error()));
    for (auto const& store : *objects) {
        auto object = SystemObject::create(root, *server, store);
        if (!object)
            return std::unexpected(std::move(object.error()));
        auto uuid = (*object)->uuid();
        server->objects_.set(uuid, std::move(*object));
    }
    auto lastSpawn = diskStore.get<double>("lastSpawn");
    if (!lastSpawn)
        return std::unexpected(std::move(lastSpawn.error()));
    server->lastSpawn_ = *lastSpawn;
    auto interval = diskStore.get<double>("objectSpawnTime");
    if (!interval)
        return std::unexpected(std::move(interval.error()));
    server->objectSpawnTime_ = *interval;
    auto spawned = server->spawn_objects_(binding.snapshot());
    if (!spawned)
        return std::unexpected(std::move(spawned.error()));
    return server;
}

std::expected<void, StarException>
SystemWorldServer::set_client_destination(ConnectionId const& clientId,
                                          SystemLocation const& destination) {
    auto ship = client_ship(clientId);
    if (!ship)
        return std::unexpected(StarException::format("No system ship for client {}", clientId));
    ship->set_destination(destination);
    return {};
}

std::shared_ptr<SystemClientShip> SystemWorldServer::client_ship(ConnectionId clientId) const {
    if (auto uuid = clientShips_.find_ref(clientId))
        return ships_.value(uuid->get());
    return {};
}

std::expected<SystemLocation, StarException>
SystemWorldServer::client_ship_location(ConnectionId clientId) const {
    auto ship = client_ship(clientId);
    if (!ship)
        return std::unexpected(StarException::format("No system ship for client {}", clientId));
    return ship->system_location();
}

std::expected<std::optional<std::pair<WarpAction, WarpMode>>, StarException>
SystemWorldServer::client_warp_action(ConnectionId clientId) const {
    auto ship = client_ship(clientId);
    if (!ship)
        return std::unexpected(StarException::format("No system ship for client {}", clientId));
    auto location = ship->system_location();
    if (std::holds_alternative<Uuid>(location)) {
        auto action = object_warp_action(std::get<Uuid>(location));
        if (!action)
            return std::unexpected(std::move(action.error()));
        if (*action)
            return std::optional(std::pair<WarpAction, WarpMode>(**action, WarpMode::DeployOnly));
    } else if (std::holds_alternative<CelestialCoordinate>(location)) {
        return std::optional(
            std::pair<WarpAction, WarpMode>(WarpToWorld(CelestialWorldId(
                                                std::get<CelestialCoordinate>(location))),
                                            WarpMode::BeamOrDeploy));
    } else if (std::holds_alternative<Vec2F>(location)) {
        auto const& position = std::get<Vec2F>(location);
        auto match = match_asteroid_(position);
        if (!match)
            return std::unexpected(std::move(match.error()));
        if (*match) {
            float targetX = (position.angle() / (2 * std::numbers::pi)) * (*match)->worldWidth;
            return std::optional(
                std::pair<WarpAction, WarpMode>(WarpToWorld(CelestialWorldId((*match)->coordinate),
                                                            SpawnTargetX(targetX)),
                                                WarpMode::DeployOnly));
        }
    }
    return std::optional<std::pair<WarpAction, WarpMode>>{};
}

std::expected<SkyParameters, StarException>
SystemWorldServer::client_sky_parameters(ConnectionId clientId) const {
    auto ship = client_ship(clientId);
    if (!ship)
        return std::unexpected(StarException::format("No system ship for client {}", clientId));
    return location_sky_parameters_(ship->system_location());
}

List<ConnectionId> SystemWorldServer::clients() const {
    return clientShips_.keys();
}

std::expected<void, StarException> SystemWorldServer::add_client_ship(ConnectionId clientId,
                                                                      Uuid const& uuid,
                                                                      float shipSpeed,
                                                                      SystemLocation location) {
    if (std::holds_alternative<Uuid>(location))
        if (!get_object(std::get<Uuid>(location)))
            location.emplace<0>();
    if (std::holds_alternative<std::monostate>(location))
        location = random_arrival_position();
    auto created = SystemClientShip::create(*this, uuid, shipSpeed, location);
    if (!created)
        return std::unexpected(std::move(created.error()));
    auto ship = std::move(*created);
    clientShips_.set(clientId, uuid);
    bool const inserted = ships_.insert_or_assign(uuid, ship).second;
    clientNetVersions_.set(clientId, {{}, {}});
    outgoingPackets_.set(clientId, {});
    if (!inserted) {
        // A replacement must survive pending destruction and start a fresh net history.
        shipDestroyQueue_.filter([&](Uuid const& queuedUuid) { return queuedUuid != uuid; });
        for (auto&& versions : clientNetVersions_.value_view())
            versions.ships.remove(uuid);
    }
    List<ByteArray> objectStores;
    objectStores.reserve(objects_.size());
    for (auto const& object : objects_.value_view()) {
        auto store = object->net_store();
        if (!store)
            return std::unexpected(std::move(store.error()));
        objectStores.push_back(std::move(*store));
    }
    List<ByteArray> shipStores;
    shipStores.reserve(ships_.size() - 1);
    for (auto const& otherShip : ships_.value_view()) {
        if (otherShip->uuid() != uuid) {
            auto store = otherShip->net_store();
            if (!store)
                return std::unexpected(std::move(store.error()));
            shipStores.push_back(std::move(*store));
        }
    }
    std::pair<Uuid, SystemLocation> clientShip{ship->uuid(), ship->system_location()};
    outgoingPackets_[clientId].push_back(
        std::make_shared<SystemWorldStartPacket>(systemLocation, std::move(objectStores),
                                                 std::move(shipStores), std::move(clientShip)));
    auto remaining = clientShips_.size() - 1;
    if (remaining == 0)
        return {};
    auto store = ship->net_store();
    if (!store)
        return std::unexpected(std::move(store.error()));
    for (auto otherClient : clientShips_.key_view()) {
        if (otherClient == clientId)
            continue;
        outgoingPackets_[otherClient].push_back(
            --remaining == 0 ? std::make_shared<SystemShipCreatePacket>(std::move(*store))
                             : std::make_shared<SystemShipCreatePacket>(*store));
    }
    return {};
}

std::expected<void, StarException> SystemWorldServer::remove_client_ship(ConnectionId clientId) {
    auto uuid = clientShips_.get(clientId);
    if (!uuid)
        return std::unexpected(std::move(uuid.error()));
    shipDestroyQueue_.push_back(uuid->get());
    clientShips_.remove(clientId);
    clientNetVersions_.remove(clientId);
    outgoingPackets_.remove(clientId);
    return {};
}

bool SystemWorldServer::has_ship_at_location(SystemLocation const& location) const {
    return std::ranges::any_of(ships_.value_view(), [&](auto const& ship) {
        return ship->system_location() == location;
    });
}

std::expected<List<CelestialCoordinate>, StarException>
SystemWorldServer::available_planets() const {
    auto available = planets();
    if (!available)
        return std::unexpected(std::move(available.error()));
    available->filter([this](CelestialCoordinate const& planet) {
        return std::ranges::none_of(objects_.value_view(), [&](auto const& object) {
            return object->orbit_target() == planet;
        });
    });
    return available;
}

std::expected<void, StarException> SystemWorldServer::remove_object(Uuid objectUuid) {
    auto object = get_object(objectUuid);
    if (!object)
        return std::unexpected(
            StarException::format("Cannot remove object with uuid '{}', object doesn't exist.",
                                  objectUuid.hex()));
    if (object->permanent())
        return std::unexpected(
            StarException::format("Cannot remove object with uuid '{}', object is marked permanent",
                                  objectUuid.hex()));
    if (objectDestroyQueue_.contains(objectUuid))
        return {};
    for (auto const& entry : clientShips_) {
        auto ship = client_ship(entry.first);
        if (!ship)
            return std::unexpected(
                StarException::format("No system ship for client {}", entry.first));
        auto location = ship->system_location();
        auto destination = ship->destination();
        if ((std::holds_alternative<Uuid>(location) && std::get<Uuid>(location) == objectUuid) ||
            (std::holds_alternative<Uuid>(destination) &&
             std::get<Uuid>(destination) == objectUuid)) {
            auto position = system_location_position(objectUuid);
            if (!position)
                return std::unexpected(std::move(position.error()));
            if (!*position)
                return std::unexpected(
                    StarException("Cannot leave a system object with no position"));
            ship->set_destination(**position);
        }
    }
    objectDestroyQueue_.push_back(objectUuid);
    return {};
}

std::expected<bool, StarException>
SystemWorldServer::add_object(std::shared_ptr<SystemObject> object, bool doRangeCheck) {
    if (doRangeCheck) {
        CelestialCoordinate system(systemLocation);
        auto orbits = celestialDatabase->child_orbits(system);
        if (!orbits)
            return std::unexpected(std::move(orbits.error()));
        auto outerOrbit = std::ranges::max_element(*orbits);
        if (outerOrbit == orbits->end())
            return std::unexpected(OutOfRangeException("last() called on empty list"));
        auto outer = system.child(*outerOrbit);
        if (!outer)
            return std::unexpected(std::move(outer.error()));
        auto allPlanets = planets();
        if (!allPlanets)
            return std::unexpected(std::move(allPlanets.error()));
        float const radius = object->position().magnitude();
        float const padding = system_config().clientObjectSpawnPadding;
        bool blocked = false;
        std::optional<std::pair<float, float>> outerGeometry;
        for (auto const& planet : *allPlanets) {
            auto distance = planet_orbit_distance(planet);
            if (!distance)
                return std::unexpected(std::move(distance.error()));
            auto size = cluster_size(planet);
            if (!size)
                return std::unexpected(std::move(size.error()));
            if (!outerGeometry && planet == *outer)
                outerGeometry.emplace(*distance, *size);
            // The exclusion test used a float half-size, unlike the outer-bound expression.
            float const halfSize = *size / 2.0;
            blocked = blocked || std::abs(radius - *distance) < halfSize + padding;
        }
        if (!blocked) {
            for (auto const& existing : objects_.value_view()) {
                if (existing->permanent() &&
                    std::abs(radius - existing->position().magnitude()) < padding) {
                    blocked = true;
                    break;
                }
            }
        }
        // The two database queries need not agree on which planets are present.
        if (!outerGeometry) {
            auto distance = planet_orbit_distance(*outer);
            if (!distance)
                return std::unexpected(std::move(distance.error()));
            auto size = cluster_size(*outer);
            if (!size)
                return std::unexpected(std::move(size.error()));
            outerGeometry.emplace(*distance, *size);
        }
        auto const [outerDistance, outerSize] = *outerGeometry;
        float maxRange = outerDistance + outerSize / 2.0 + padding;
        maxRange += padding;
        auto starSize = planet_size(system);
        if (!starSize)
            return std::unexpected(std::move(starSize.error()));
        float const minRange = *starSize / 2.0 + padding;
        if (radius > maxRange || radius < minRange || blocked)
            return false;
    }
    objects_.set(object->uuid(), object);
    auto store = object->net_store();
    if (!store)
        return std::unexpected(std::move(store.error()));
    for (auto clientId : clientShips_ | std::views::keys)
        outgoingPackets_[clientId].push_back(std::make_shared<SystemObjectCreatePacket>(*store));
    triggerStorage_ = true;
    return true;
}

std::expected<void, StarException> SystemWorldServer::update(float dt) {
    auto binding = root().content().pin();
    for (auto const& entry : ships_) {
        auto updated = entry.second->server_update(*this, dt);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }
    for (auto const& entry : objects_) {
        auto updated = entry.second->server_update(*this, dt);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
        if (entry.second->should_destroy() && !has_ship_at_location(entry.first)) {
            auto removed = remove_object(entry.first);
            if (!removed)
                return std::unexpected(std::move(removed.error()));
        }
    }
    auto spawned = spawn_objects_(binding.snapshot());
    if (!spawned)
        return std::unexpected(std::move(spawned.error()));
    auto queued = queue_update_packets_();
    if (!queued)
        return std::unexpected(std::move(queued.error()));
    for (auto uuid : std::exchange(objectDestroyQueue_, {})) {
        for (auto&& entry : clientNetVersions_) {
            entry.second.objects.remove(uuid);
            outgoingPackets_[entry.first].push_back(
                std::make_shared<SystemObjectDestroyPacket>(uuid));
        }
        objects_.remove(uuid);
        triggerStorage_ = true;
    }
    for (auto uuid : std::exchange(shipDestroyQueue_, {})) {
        for (auto&& entry : clientNetVersions_) {
            entry.second.ships.remove(uuid);
            outgoingPackets_[entry.first].push_back(
                std::make_shared<SystemShipDestroyPacket>(uuid));
        }
        ships_.remove(uuid);
        triggerStorage_ = true;
    }
    return {};
}

List<std::shared_ptr<SystemObject>> SystemWorldServer::objects() const {
    return objects_.values();
}

List<Uuid> SystemWorldServer::object_keys() const {
    return objects_.keys();
}

std::shared_ptr<SystemObject> SystemWorldServer::get_object(Uuid const& uuid) const {
    return objects_.maybe(uuid).value_or(std::shared_ptr<SystemObject>{});
}

std::expected<void, StarException> SystemWorldServer::queue_update_packets_() {
    auto collectDeltas =
        [](auto const& entities, HashMap<Uuid, std::uint64_t>& versions,
           HashMap<Uuid, ByteArray>& updates) -> std::expected<void, StarException> {
        for (auto const& [uuid, entity] : entities) {
            auto version = versions.find(uuid);
            bool const known = version != versions.end();
            auto update = entity->write_net_state(known ? version->second : 0, {});
            if (!update)
                return std::unexpected(std::move(update.error()));
            if (known)
                version->second = update->second;
            else
                versions.try_emplace(uuid, update->second);
            if (!update->first.empty())
                updates.try_emplace(uuid, std::move(update->first));
        }
        return {};
    };

    for (auto&& [clientId, versions] : clientNetVersions_) {
        HashMap<Uuid, ByteArray> shipUpdates;
        if (auto collected = collectDeltas(ships_, versions.ships, shipUpdates); !collected)
            return std::unexpected(std::move(collected.error()));
        HashMap<Uuid, ByteArray> objectUpdates;
        if (auto collected = collectDeltas(objects_, versions.objects, objectUpdates); !collected)
            return std::unexpected(std::move(collected.error()));
        outgoingPackets_[clientId].push_back(
            std::make_shared<SystemWorldUpdatePacket>(std::move(objectUpdates),
                                                      std::move(shipUpdates)));
    }
    return {};
}

std::expected<void, StarException>
SystemWorldServer::handle_incoming_packet(ConnectionId, std::shared_ptr<Packet> packet) {
    if (auto spawn = as<SystemObjectSpawnPacket>(packet)) {
        RandomSource random(root().random().next_u64());
        // value_or previously evaluated this draw even for an explicit position.
        auto randomPosition = random_object_spawn_position_(random);
        if (!randomPosition)
            return std::unexpected(std::move(randomPosition.error()));
        auto position = spawn->position.value_or(*randomPosition);
        auto config = system_object_config(spawn->typeName, spawn->uuid);
        if (!config)
            return std::unexpected(std::move(config.error()));
        auto object = SystemObject::create(root(), std::move(*config), spawn->uuid, position,
                                           time(), spawn->parameters);
        if (!object)
            return std::unexpected(std::move(object.error()));
        auto added = add_object(std::move(*object), spawn->position.has_value());
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    return {};
}

List<std::shared_ptr<Packet>> SystemWorldServer::pull_outgoing_packets(ConnectionId clientId) {
    return std::exchange(outgoingPackets_[clientId], {});
}

bool SystemWorldServer::triggered_storage() {
    bool store = triggerStorage_;
    triggerStorage_ = false;
    return store;
}

std::expected<Json, StarException> SystemWorldServer::disk_store() {
    JsonArray objects;
    objects.reserve(objects_.size());
    for (auto const& entry : objects_) {
        auto store = entry.second->disk_store();
        if (!store)
            return std::unexpected(std::move(store.error()));
        objects.push_back(std::move(*store));
    }
    return JsonObject{{"location", json_from_vec3i(systemLocation)},
                      {"objects", std::move(objects)},
                      {"lastSpawn", lastSpawn_},
                      {"objectSpawnTime", objectSpawnTime_}};
}

std::expected<void, StarException>
SystemWorldServer::place_initial_objects_(ContentSnapshot const& content) {
    auto assets = content.get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/systemworld.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    RandomSource random(
        static_random_u64("SystemWorldGeneration", Star::to_string(systemLocation)));
    auto pools = required_object_pool<JsonArray>(*config, "initialObjectPools");
    if (!pools)
        return std::unexpected(std::move(pools.error()));
    Json spawn(pools->select(random));
    auto count = spawn.get<std::int64_t>(0);
    if (!count)
        return std::unexpected(std::move(count.error()));
    if (*count > 0) {
        auto pool = required_object_pool<String>(spawn, 1);
        if (!pool)
            return std::unexpected(std::move(pool.error()));
        for (int i = 0; i < static_cast<int>(*count); ++i) {
            Uuid uuid(root().random());
            auto config = system_object_config(pool->select(random), uuid);
            if (!config)
                return std::unexpected(std::move(config.error()));
            auto position = random_object_spawn_position_(random);
            if (!position)
                return std::unexpected(std::move(position.error()));
            auto object = SystemObject::create(root(), std::move(*config), uuid, *position, time());
            if (!object)
                return std::unexpected(std::move(object.error()));
            (*object)->enter_orbit(CelestialCoordinate(systemLocation), {0, 0}, time());
            objects_.set(uuid, std::move(*object));
        }
    }
    return {};
}

std::expected<void, StarException>
SystemWorldServer::spawn_objects_(ContentSnapshot const& content) {
    double diff = std::min(system_config().objectSpawnCycle, time() - lastSpawn_);
    lastSpawn_ = time() - diff;
    WeightedPool<String> pool;
    std::weak_ptr<JsonArray const> poolSource;
    while (diff > objectSpawnTime_) {
        lastSpawn_ += objectSpawnTime_;
        auto interval = root().random().uniform_float(system_config().objectSpawnInterval[0],
                                                      system_config().objectSpawnInterval[1]);
        if (!interval)
            return std::unexpected(std::move(interval.error()));
        objectSpawnTime_ = *interval;
        diff = time() - lastSpawn_;
        auto assets = content.get<Assets>();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto poolJson = (*assets)->json("/systemworld.config:objectSpawnPool");
        if (!poolJson)
            return std::unexpected(std::move(poolJson.error()));
        auto poolArray = poolJson->array_ptr();
        if (!poolArray)
            return std::unexpected(std::move(poolArray.error()));
        // Keep the asset lookup (and its errors) on each iteration. A reload replaces the
        // immutable array; a weak identity also lets normal asset cache cleanup proceed.
        if (poolSource.owner_before(*poolArray) || poolArray->owner_before(poolSource)) {
            auto parsed = poolJson->as<WeightedPool<String>>();
            if (!parsed)
                return std::unexpected(std::move(parsed.error()));
            pool = std::move(*parsed);
            poolSource = *poolArray;
        }
        String name = pool.select(root().random());
        Uuid uuid(root().random());
        auto config = system_object_config(name, uuid);
        if (!config)
            return std::unexpected(std::move(config.error()));
        RandomSource random(root().random().next_u64());
        auto position = random_object_spawn_position_(random);
        if (!position)
            return std::unexpected(std::move(position.error()));
        std::shared_ptr<SystemObject> object;
        if (time() > lastSpawn_ + objectSpawnTime_ && config->moving) {
            auto targets = available_planets();
            if (!targets)
                return std::unexpected(std::move(targets.error()));
            if (!targets->empty()) {
                auto selected = root().random().sample_ref(*targets);
                if (!selected)
                    return std::unexpected(std::move(selected.error()));
                auto const& target = selected->get();
                auto targetPosition = planet_position(target);
                if (!targetPosition)
                    return std::unexpected(std::move(targetPosition.error()));
                auto size = cluster_size(target);
                if (!size)
                    return std::unexpected(std::move(size.error()));
                auto relative = (*position - *targetPosition).normalized() *
                                (*size / 2.0 + config->orbitDistance);
                auto created = SystemObject::create(root(), std::move(*config), uuid,
                                                    *targetPosition + relative, lastSpawn_);
                if (!created)
                    return std::unexpected(std::move(created.error()));
                object = std::move(*created);
                object->enter_orbit(target, *targetPosition, lastSpawn_);
            }
        }
        if (!object) {
            auto created =
                SystemObject::create(root(), std::move(*config), uuid, *position, lastSpawn_);
            if (!created)
                return std::unexpected(std::move(created.error()));
            object = std::move(*created);
        }
        auto added = add_object(std::move(object), false);
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    return {};
}

std::expected<Vec2F, StarException>
SystemWorldServer::random_object_spawn_position_(RandomSource& random) const {
    CelestialCoordinate system(systemLocation);
    auto const& config = system_config();
    auto orbits = celestialDatabase->child_orbits(system);
    if (!orbits)
        return std::unexpected(std::move(orbits.error()));
    if (orbits->empty())
        return std::unexpected(
            OutOfRangeException("Cannot choose a spawn range in a system with no orbits"));
    orbits->sort();
    auto starSize = planet_size(system);
    if (!starSize)
        return std::unexpected(std::move(starSize.error()));
    float innerEdge = *starSize / 2.0 + config.objectSpawnPadding;
    List<Vec2F> ranges;
    ranges.reserve(orbits->size() + 1);
    for (int orbit : *orbits) {
        auto planet = system.child(orbit);
        if (!planet)
            return std::unexpected(std::move(planet.error()));
        auto distance = planet_orbit_distance(*planet);
        if (!distance)
            return std::unexpected(std::move(distance.error()));
        auto size = cluster_size(*planet);
        if (!size)
            return std::unexpected(std::move(size.error()));
        ranges.emplace_back(innerEdge, *distance - *size / 2.0 - config.objectSpawnPadding);
        innerEdge = *distance + *size / 2.0 + config.objectSpawnPadding;
    }
    ranges.emplace_back(innerEdge, innerEdge + config.objectSpawnPadding);
    auto selected = random.sample_ref(ranges);
    if (!selected)
        return std::unexpected(std::move(selected.error()));
    auto const& range = selected->get();
    return Vec2F::with_angle(random.uniform_float() * std::numbers::pi * 2.0,
                             range[0] + random.uniform_float() * (range[1] - range[0]));
}

std::expected<std::optional<SystemWorldServer::AsteroidMatch>, StarException>
SystemWorldServer::match_asteroid_(Vec2F const& position) const {
    float const radius = position.magnitude();
    float const beamDistance = system_config().asteroidBeamDistance;
    auto allPlanets = planets();
    if (!allPlanets)
        return std::unexpected(std::move(allPlanets.error()));
    for (auto& planet : *allPlanets) {
        auto planetPosition = planet_position(planet);
        if (!planetPosition)
            return std::unexpected(std::move(planetPosition.error()));
        if (std::abs(radius - planetPosition->magnitude()) > beamDistance)
            continue;
        auto parameters = celestialDatabase->parameters(planet);
        if (!parameters)
            return std::unexpected(std::move(parameters.error()));
        if (*parameters) {
            if (auto asteroids =
                    as<AsteroidsWorldParameters>((**parameters).visitable_parameters()))
                return std::optional<AsteroidMatch>(std::in_place, std::move(planet),
                                                    std::move(**parameters),
                                                    asteroids->worldSize[0]);
        }
    }
    return std::nullopt;
}

std::expected<SkyParameters, StarException>
SystemWorldServer::location_sky_parameters_(SystemLocation const& location) const {
    if (std::holds_alternative<CelestialCoordinate>(location))
        return SkyParameters::create(root(), std::get<CelestialCoordinate>(location),
                                     celestialDatabase);

    auto const& config = system_config();
    if (std::holds_alternative<Vec2F>(location)) {
        auto match = match_asteroid_(std::get<Vec2F>(location));
        if (!match)
            return std::unexpected(std::move(match.error()));
        if (*match)
            return SkyParameters::create(root(), (*match)->coordinate, *celestialDatabase,
                                         (*match)->parameters);
        return config.emptySkyParameters;
    }

    CelestialCoordinate target;
    std::shared_ptr<SystemObject> object;
    if (std::holds_alternative<Uuid>(location)) {
        auto const& uuid = std::get<Uuid>(location);
        object = get_object(uuid);
        if (!object)
            return std::unexpected(
                StarException::format("No system object {} for sky parameters", uuid.hex()));
        if (auto orbitTarget = object->orbit_target())
            target = *orbitTarget;
    } else if (std::holds_alternative<CelestialOrbit>(location)) {
        target = std::get<CelestialOrbit>(location).target;
    }

    if (!target.is_planetary_body())
        return object ? object->sky_parameters() : config.emptySkyParameters;
    auto parameters = celestialDatabase->parameters(target);
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    if (!*parameters)
        return std::unexpected(StarException("No celestial parameters for orbited planet"));

    SkyParameters sky = object ? object->sky_parameters() : config.emptySkyParameters;
    auto const& planet = **parameters;
    auto visitable = planet.visitable_parameters();
    if (!visitable)
        return sky;
    if (!is<TerrestrialWorldParameters>(visitable)) {
        auto horizons = CelestialGraphics::world_horizon_images(root(), planet);
        if (!horizons)
            return std::unexpected(std::move(horizons.error()));
        if (sky.horizonImages.empty())
            sky.horizonImages = std::move(*horizons);
        else
            sky.horizonImages.insert(sky.horizonImages.begin(),
                                     std::make_move_iterator(horizons->begin()),
                                     std::make_move_iterator(horizons->end()));
        return sky;
    }

    auto children = celestialDatabase->children(target);
    if (!children)
        return std::unexpected(std::move(children.error()));
    // Finish the database queries before drawing, so lookup errors still take
    // precedence over graphics errors.
    List<CelestialParameters> satellites;
    satellites.reserve(children->size());
    for (auto const& coordinate : *children) {
        auto satellite = celestialDatabase->parameters(coordinate);
        if (!satellite)
            return std::unexpected(std::move(satellite.error()));
        if (*satellite)
            satellites.push_back(std::move(**satellite));
    }

    auto seed = static_random_u64(Star::to_string(systemLocation));
    sky.nearbyMoons.reserve(sky.nearbyMoons.size() + 1 + satellites.size());
    auto appendBody = [&](CelestialParameters const& world,
                          CelestialParameters const& shadow) -> std::expected<void, StarException> {
        Vec2F position{static_random_float(seed, world.seed(), "x"),
                       static_random_float(seed, world.seed(), "y")};
        auto layers = CelestialGraphics::draw_world(root(), world, std::cref(shadow));
        if (!layers)
            return std::unexpected(std::move(layers.error()));
        sky.nearbyMoons.push_back({std::move(*layers), position});
        return {};
    };
    CelestialParameters const defaultShadow;
    if (auto drawn = appendBody(planet, defaultShadow); !drawn)
        return std::unexpected(std::move(drawn.error()));
    for (auto const& satellite : satellites)
        if (auto drawn = appendBody(satellite, planet); !drawn)
            return std::unexpected(std::move(drawn.error()));
    return sky;
}

}  // namespace Star
