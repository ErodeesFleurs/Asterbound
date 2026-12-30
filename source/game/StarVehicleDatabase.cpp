import std;
import star.byte_array;
import star.data_stream;
import star.data_stream_devices;
import star.format;
import star.json;
import star.json_schema;
import star.net_compatibility;
import star.string;

import star.assets;
import star.rebuilder;
import star.resource_graph;
import star.vehicle;
import star.vehicle_database;

namespace Star {
class Root;

std::expected<std::shared_ptr<VehicleDatabase>, StarException>
VehicleDatabase::create(ResourceInputs<VehicleDatabase> const& inputs, Root& root) {
    struct MakeShared final : VehicleDatabase {
        explicit MakeShared(Root& root) : VehicleDatabase(root) {}
    };
    auto database = std::make_shared<MakeShared>(root);
    auto const& assets = inputs.get<Assets>();
    auto rebuilder = Rebuilder::create(assets, root, "vehicle");
    if (!rebuilder)
        return std::unexpected(std::move(rebuilder.error()));
    database->rebuilder_ = std::move(*rebuilder);
    auto files = assets.scan_extension("vehicle");
    if (!files)
        return std::unexpected(std::move(files.error()));
    if (auto queued = assets.queue_jsons(files->get()); !queued)
        return std::unexpected(std::move(queued.error()));
    database->vehicles_.reserve(files->get().size());
    for (auto const& scannedFile : files->get()) {
        auto const& file = scannedFile.string();
        auto registered =
            assets.json(file).and_then([&](Json&& config) -> std::expected<void, StarException> {
                auto name = json_detail::string_field(config, "name");
                if (!name)
                    return std::unexpected(std::move(name.error()));
                auto [entry, inserted] =
                    database->vehicles_.try_emplace(name->get(), file, std::move(config),
                                                    assets.origin(file));
                if (!inserted)
                    return std::unexpected(
                        VehicleDatabaseException::format("Repeat vehicle name '{}'", entry->first));
                return {};
            });
        if (!registered)
            return std::unexpected(
                VehicleDatabaseException(Star::format("Error loading vehicle '{}'", file),
                                         assets.with_asset_context(std::move(registered.error()),
                                                                   file, "Loading vehicle")));
    }
    return database;
}

std::expected<std::shared_ptr<Vehicle>, StarException>
VehicleDatabase::create(String const& vehicleName, Json extraConfig) const {
    auto configPair = vehicles_.find_ref(vehicleName);
    if (!configPair)
        return std::unexpected(
            VehicleDatabaseException::format("No such vehicle named '{}'", vehicleName));
    auto const& [path, config, origin] = configPair->get();
    auto vehicle = Vehicle::create(root_, config, path, std::move(extraConfig));
    if (vehicle)
        (*vehicle)->origin_ = origin;
    return vehicle;
}

std::expected<std::shared_ptr<Vehicle>, StarException>
VehicleDatabase::net_load(ByteArray const& netStore, NetCompatibilityRules rules) const {
    DataStreamReader ds(netStore.span());
    ds.set_stream_compatibility_version(rules);
    auto name = ds.read<String>();
    if (!name)
        return std::unexpected(std::move(name.error()));
    auto dynamicConfig = ds.read<Json>();
    if (!dynamicConfig)
        return std::unexpected(std::move(dynamicConfig.error()));
    return create(*name, std::move(*dynamicConfig));
}

std::expected<Json, StarException> VehicleDatabase::disk_store(Vehicle const& vehicle) const {
    auto name = json_detail::require_field(vehicle.base_config(), "name");
    if (!name)
        return std::unexpected(std::move(name.error()));
    auto state = vehicle.disk_store();
    if (!state)
        return state;
    return JsonObject{{"name", name->get()},
                      {"dynamicConfig", vehicle.dynamic_config()},
                      {"state", std::move(*state)}};
}

std::expected<std::shared_ptr<Vehicle>, StarException>
VehicleDatabase::disk_load(Json const& diskStore) const {
    return rebuilder_->load_with_repair(diskStore, [this](Json const& store) {
        return load_disk_candidate_(store);
    });
}

std::expected<std::shared_ptr<Vehicle>, StarException>
VehicleDatabase::load_disk_candidate_(Json const& store) const {
    struct Header {
        String name;
        Json dynamicConfig;
    };
    constexpr auto HEADER =
        json_read_schema(json_fields::read_required("name", &Header::name),
                         json_fields::read_required("dynamicConfig", &Header::dynamicConfig));
    Header saved;
    if (auto read = HEADER.read_into(store, saved); !read)
        return std::unexpected(std::move(read.error()));
    auto candidate = create(saved.name, std::move(saved.dynamicConfig));
    if (!candidate)
        return candidate;
    auto state = json_detail::require_field(store, "state");
    if (!state)
        return std::unexpected(std::move(state.error()));
    if (auto loaded = (*candidate)->disk_load(state->get()); !loaded)
        return std::unexpected(std::move(loaded.error()));
    return candidate;
}

}  // namespace Star
