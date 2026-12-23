import std;
import star.casting;
import star.container_object;
import star.entity;
import star.format;
import star.game_types;
import star.item;
import star.item_bag;
import star.json;
import star.list;
import star.message_types;
import star.object;
import star.object_database;
import star.rect;
import star.root;
import star.rpc_promise;
import star.stress_benchmarks;
import star.string;
import star.vector;
import star.wiring;
import star.world;
import star.world_server;

namespace Star {
namespace {

constexpr int COLUMNS = 16;
constexpr int PITCH = 5;
constexpr int LEFT = 928;

bool factory_inventory(ContainerObject const& machine, std::uint64_t stone, std::uint64_t batches) {
    auto slots = machine.item_bag()->item_slots();
    if (slots.size() != 24)
        return false;
    std::uint64_t input = 0, scrap = 0, slag = 0;
    for (std::size_t i = 0; i < slots.size(); ++i) {
        auto const& item = slots[i];
        if (!item || !item->count())
            continue;
        if (i < 16 && item->name() == "cobblestonematerial")
            input += item->count();
        else if (i >= 16 && item->name() == "ap_scrap")
            scrap += item->count();
        else if (i >= 16 && item->name() == "ap_slag")
            slag += item->count();
        else
            return false;
    }
    return input == stone && scrap == batches && slag == batches;
}

std::expected<void, StarException> validate_reclaimer(WorldServer& world, EntityId id) {
    auto machine = world.get<ContainerObject>(id);
    if (!machine || !machine->is_master() || !factory_inventory(*machine, 16, 1))
        return std::unexpected(StarException(
            Star::format("Reclaimer {} missing or expected 16 cobblestone, one scrap and one slag",
                         id)));
    auto working = machine->node_state({WireDirection::Output, 0});
    if (!working)
        return std::unexpected(std::move(working.error()));
    auto reply = machine->dispatch_message(SERVER_CONNECTION_ID, "ap.status", {});
    if (!reply)
        return std::unexpected(std::move(reply.error()));
    if (!*reply || !std::holds_alternative<Json>(**reply))
        return std::unexpected(
            StarException(Star::format("Reclaimer {} did not report ap.status", id)));
    auto const& status = std::get<Json>(**reply);
    auto recipe = status.get<String>("recipeId");
    auto elapsed = status.get<double>("elapsed");
    // At 272 ticks the second three-second batch is in progress (15-tick script cadence).
    if (!*working || !recipe || *recipe != "stone_recovery" || status.get<int>("batches") != 1 ||
        !elapsed || !(*elapsed >= 1.0 && *elapsed < 2.0))
        return std::unexpected(StarException(
            Star::format("Reclaimer {} is not processing its second stone_recovery batch", id)));
    return {};
}

}  // namespace

std::expected<void, StarException> prepare_stress_factory(StressScene& scene, Root& root,
                                                          unsigned count) {
    auto objects = root.content().get<ObjectDatabase>();
    if (!objects)
        return std::unexpected(std::move(objects.error()));
    if (auto floors = scene.place_floors(root, LEFT, COLUMNS * PITCH, 928, 6, count / COLUMNS);
        !floors)
        return floors;

    scene.region = RectI(912, 912, 1024, 992);
    // ContainerObject initializes the actual bag. Leave selection and timing to the mod.
    Json const stock = JsonObject{
        {"initialItems", JsonArray{JsonObject{{"name", "cobblestonematerial"}, {"count", 32}}}}};
    std::vector<EntityId> ids;
    ids.reserve(count);
    for (unsigned i = 0; i < count; ++i) {
        int column = int(i % COLUMNS);
        int y = 928 + int(i / COLUMNS) * 6;
        Vec2I position(LEFT + column * PITCH + 2, y + 1);
        auto placed = (*objects)->create_for_placement(*scene.world, "ap_reclaimer", position,
                                                       Direction::Right, stock);
        if (!placed)
            return std::unexpected(std::move(placed.error()));
        auto machine = as<ContainerObject>(*placed);
        if (!machine)
            return std::unexpected(
                StarException(Star::format("Cannot place ap_reclaimer at {}", position)));
        if (auto added = scene.world->add_entity(machine); !added)
            return std::unexpected(std::move(added.error()));
        if (!factory_inventory(*machine, 32, 0))
            return std::unexpected(
                StarException(Star::format("Invalid reclaimer stock at {}", position)));
        ids.push_back(machine->entity_id());
    }
    scene.validate = [world = scene.world,
                      ids = std::move(ids)]() -> std::expected<std::size_t, StarException> {
        for (auto id : ids) {
            if (auto result = validate_reclaimer(*world, id); !result)
                return std::unexpected(std::move(result.error()));
        }
        return ids.size();
    };
    return {};
}

}  // namespace Star
