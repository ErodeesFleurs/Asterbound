import std;
import star.celestial_coordinate;
import star.celestial_database;
import star.entity;
import star.file;
import star.format;
import star.io_device;
import star.rect;
import star.root;
import star.stress_benchmarks;
import star.string;
import star.vector;
import star.world_server;
import star.world_template;

namespace Star {
namespace {

struct CityWorld {
    String directory;
    std::shared_ptr<CelestialMasterDatabase> database;
    std::shared_ptr<WorldServer> world;

    ~CityWorld() {
        if (world)
            (void)world->close();
        if (database)
            (void)database->close();
        (void)File::remove_all(directory);
    }
};

std::expected<std::size_t, StarException> count_city_objects(WorldServer& world,
                                                             RectI const& region) {
    auto active = world.region_active(region);
    if (!active)
        return std::unexpected(std::move(active.error()));
    if (!*active)
        return std::unexpected(StarException("Arcana city region is not fully active"));

    RectF const bounds(region);
    std::size_t objects = 0;
    std::size_t lights = 0;
    std::size_t doors = 0;
    auto scanned = world.for_each_entity(bounds,
                                         [&](std::shared_ptr<Entity> const& entity)
                                             -> std::expected<void, StarException> {
                                             if (entity->entity_type() == EntityType::Object &&
                                                 bounds.contains(entity->position())) {
                                                 auto name = entity->trace_name();
                                                 objects += name.starts_with("arcana_exousia_");
                                                 lights += name == "arcana_exousia_ship_light_1";
                                                 doors += name == "arcana_exousia_modern_door_2";
                                             }
                                             return {};
                                         });
    if (!scanned)
        return std::unexpected(std::move(scanned.error()));
    if (!lights || !doors)
        return std::unexpected(
            StarException::
                format("Expected Arcana's Exousia tower at (2642, 1043); found {} Exousia objects, "
                       "{} ship lights and {} modern doors. Check Arcana assets and world "
                       "generation.",
                       objects, lights, doors));
    return objects;
}

}  // namespace

std::expected<void, StarException> prepare_stress_city(StressScene& scene, Root& root) {
    auto directory = File::temporary_directory(root.random());
    if (!directory)
        return std::unexpected(std::move(directory.error()));
    auto city = std::make_shared<CityWorld>();
    city->directory = std::move(*directory);
    auto database = CelestialMasterDatabase::create(root, File::relative_to(city->directory,
                                                                            "universe.chunks"));
    if (!database)
        return std::unexpected(std::move(database.error()));
    city->database = std::move(*database);
    CelestialCoordinate const coordinate(Vec3I{-466324156, -304775632, -58623414}, 3);
    auto worldTemplate = WorldTemplate::create(root, coordinate, city->database);
    if (!worldTemplate)
        return std::unexpected(std::move(worldTemplate.error()));
    auto storage = File::ephemeral_file(root.random());
    if (!storage)
        return std::unexpected(std::move(storage.error()));
    auto world = WorldServer::create(root, *worldTemplate, std::move(*storage));
    if (!world)
        return std::unexpected(std::move(world.error()));
    city->world = std::move(*world);

    // Sample the dense middle of the tower without activating a fourth sector on either axis.
    auto region = RectI::with_center({2642, 1043}, {88, 88});
    if (auto generated = city->world->generate_region(region); !generated)
        return generated;

    // Keep the private universe alive through world shutdown, even without the validator.
    scene.world = std::shared_ptr<WorldServer>(city, city->world.get());
    scene.region = region;
    scene.validate = [city = std::move(city), region] {
        return count_city_objects(*city->world, region);
    };
    return {};
}

}  // namespace Star
