import std;
import star.casting;
import star.entity;
import star.format;
import star.game_types;
import star.item;
import star.item_database;
import star.item_descriptor;
import star.item_drop;
import star.json;
import star.mobile_entity;
import star.rect;
import star.root;
import star.stress_benchmarks;
import star.string;
import star.vector;
import star.world;
import star.world_server;

namespace Star {
namespace {

constexpr unsigned COLUMNS = 64;
constexpr int LEFT = 952;
constexpr int BOTTOM = 928;
constexpr int PITCH = 5;
constexpr std::uint64_t STACK = 100;

int floor_y(unsigned index) {
    return BOTTOM + int(index / COLUMNS) * PITCH;
}

}  // namespace

std::expected<void, StarException> prepare_stress_drops(StressScene& scene, Root& root,
                                                        unsigned count) {
    auto database = root.content().get<ItemDatabase>();
    if (!database)
        return std::unexpected(std::move(database.error()));
    // Full stacks keep the normal proximity searches without shrinking the timed population.
    auto descriptor = ItemDescriptor::create("cobblestonematerial", STACK,
                                             JsonObject{{"maxStack", STACK}});
    if (!descriptor)
        return std::unexpected(std::move(descriptor.error()));
    unsigned rows = (count + COLUMNS - 1) / COLUMNS;
    if (auto floors = scene.place_floors(root, LEFT, 40, BOTTOM, PITCH, rows); !floors)
        return floors;
    scene.region = RectI(944, 920, 1000, BOTTOM + int(rows) * PITCH + 8);
    std::vector<EntityId> ids;
    ids.reserve(count);
    for (unsigned i = 0; i < count; ++i) {
        auto item = (*database)->item(*descriptor);
        if (!item)
            return std::unexpected(std::move(item.error()));
        auto drop = ItemDrop::create(root, std::move(*item));
        if (!drop)
            return std::unexpected(std::move(drop.error()));
        (*drop)->set_position({LEFT + 4.0f + 0.5f * float(i % COLUMNS), float(floor_y(i) + 3)});
        (*drop)->set_velocity({0.0f, -8.0f});
        if (auto added = scene.world->add_entity(*drop); !added)
            return added;
        ids.push_back((*drop)->entity_id());
    }
    scene.validate = [world = scene.world,
                      ids = std::move(ids)]() -> std::expected<std::size_t, StarException> {
        for (unsigned i = 0; i < ids.size(); ++i) {
            auto drop = world->get<ItemDrop>(ids[i]);
            if (!drop || !drop->is_master())
                return std::unexpected(StarException::format("Missing master drop {}", ids[i]));
            auto item = drop->item();
            auto height = drop->position()[1] - float(floor_y(i));
            if (!item || item->name() != "cobblestonematerial" || item->count() != STACK ||
                !(height >= 1.0f && height < 3.0f))
                return std::unexpected(StarException::format(
                    "Drop {} did not land intact on its floor (height {})", ids[i], height));
        }
        return ids.size();
    };
    return {};
}

}  // namespace Star
