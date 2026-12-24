import std;
import star.casting;
import star.entity;
import star.format;
import star.game_types;
import star.json;
import star.object;
import star.object_database;
import star.rect;
import star.root;
import star.stress_benchmarks;
import star.string;
import star.vector;
import star.world;
import star.world_server;

namespace Star {
namespace {

constexpr unsigned COLUMNS = 32;
constexpr int LEFT = 896;
constexpr int BOTTOM = 896;
constexpr int PITCH = 5;

Vec2I chair_position(unsigned index) {
    return {LEFT + int(index % COLUMNS) * PITCH + 2, BOTTOM + int(index / COLUMNS) * PITCH + 1};
}

std::expected<EntityId, StarException> place_chair(WorldServer& world, ObjectDatabase const& objects,
                                                   unsigned index) {
    auto position = chair_position(index);
    auto chair = objects.create_for_placement(world, "woodenchair", position, Direction::Left);
    if (!chair)
        return std::unexpected(std::move(chair.error()));
    if (!*chair)
        return std::unexpected(StarException::format("Cannot place woodenchair at {}", position));
    if (auto added = world.add_entity(*chair); !added)
        return std::unexpected(std::move(added.error()));
    if (!(*chair)->in_world())
        return std::unexpected(StarException::format("Chair admission rejected at {}", position));
    return (*chair)->entity_id();
}

struct Building {
    std::vector<EntityId> ids;
    std::size_t replacements = 0;
};

}  // namespace

std::expected<void, StarException> prepare_stress_building(StressScene& scene, Root& root,
                                                           unsigned count, bool churn) {
    if (!count || count % COLUMNS)
        return std::unexpected(StarException("Building workload requires complete rows"));
    auto objects = root.content().get<ObjectDatabase>();
    if (!objects)
        return std::unexpected(std::move(objects.error()));
    auto rows = count / COLUMNS;
    if (auto floors = scene.place_floors(root, LEFT, COLUMNS * PITCH, BOTTOM, PITCH, rows); !floors)
        return floors;
    scene.region = RectI(LEFT - 8, BOTTOM - 8, LEFT + int(COLUMNS) * PITCH + 8,
                         BOTTOM + int(rows) * PITCH + 8);
    auto building = std::make_shared<Building>();
    building->ids.reserve(count);
    for (unsigned i = 0; i < count; ++i) {
        auto chair = place_chair(*scene.world, **objects, i);
        if (!chair)
            return std::unexpected(std::move(chair.error()));
        building->ids.push_back(*chair);
    }
    if (churn) {
        // Rotate one full floor per tick. Retain IDs only, so uninit and destruction are timed.
        // Removing without death avoids turning the workload into a growing pile of item drops.
        scene.beforeTick = [world = scene.world, objects = std::move(*objects), building,
                            count]() -> std::expected<void, StarException> {
            auto first = unsigned(building->replacements % count);
            for (unsigned i = first; i < first + COLUMNS; ++i) {
                auto& id = building->ids[i];
                if (!world->entity(id))
                    return std::unexpected(StarException::format("Lost chair {} before removal", id));
                if (auto removed = world->remove_entity(id, false); !removed)
                    return removed;
                if (world->entity(id))
                    return std::unexpected(StarException::format("Failed to retire chair {}", id));
                auto chair = place_chair(*world, *objects, i);
                if (!chair)
                    return std::unexpected(std::move(chair.error()));
                id = *chair;
            }
            building->replacements += COLUMNS;
            return {};
        };
    }
    scene.validate = [world = scene.world, building, churn,
                      count]() -> std::expected<std::size_t, StarException> {
        if (churn && !building->replacements)
            return std::unexpected(StarException("No building rows were replaced"));
        for (unsigned i = 0; i < count; ++i) {
            auto chair = world->get<Object>(building->ids[i]);
            if (!chair || !chair->is_master() || chair->name() != "woodenchair" ||
                chair->tile_position() != chair_position(i))
                return std::unexpected(StarException::format("Missing chair at {}", chair_position(i)));
        }
        return churn ? building->replacements : building->ids.size();
    };
    return {};
}

}  // namespace Star
