import std;
import star.byte_array;
import star.data_stream;
import star.data_stream_devices;
import star.format;
import star.json;
import star.net_compatibility;
import star.string;

import star.assets;
import star.rebuilder;
import star.root;
import star.vehicle;
import star.vehicle_database;

namespace Star {

std::expected<std::shared_ptr<VehicleDatabase>, StarException> VehicleDatabase::create(Root& root) {
    struct MakeShared final : VehicleDatabase {
        explicit MakeShared(Root& root) : VehicleDatabase(root) {}
    };
    auto database = std::make_shared<MakeShared>(root);
    auto rebuilder = Rebuilder::create(root, "vehicle");
    if (!rebuilder)
        return std::unexpected(std::move(rebuilder.error()));
    database->m_rebuilder = std::move(*rebuilder);
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto files = (*assets)->scan_extension("vehicle");
    if (!files)
        return std::unexpected(std::move(files.error()));
    if (auto queued = (*assets)->queue_jsons(files->get()); !queued)
        return std::unexpected(std::move(queued.error()));
    for (auto const& scannedFile : files->get()) {
        String file = scannedFile.string();
        auto load = [&]() -> std::expected<void, StarException> {
            auto config = (*assets)->json(file);
            if (!config)
                return std::unexpected(std::move(config.error()));
            auto name = config->get_string("name");
            if (!name)
                return std::unexpected(std::move(name.error()));
            if (database->m_vehicles.contains(*name))
                return std::unexpected(
                    VehicleDatabaseException::format("Repeat vehicle name '{}'", *name));
            auto added = database->m_vehicles.add(std::move(*name),
                                                  std::make_pair(file, std::move(*config)));
            if (!added)
                return std::unexpected(std::move(added.error()));
            return {};
        }();
        if (!load)
            return std::unexpected(
                VehicleDatabaseException(Star::format("Error loading vehicle '{}'", file),
                                         (*assets)->with_asset_context(std::move(load.error()),
                                                                       file, "Loading vehicle")));
    }
    return database;
}

std::expected<std::shared_ptr<Vehicle>, StarException>
VehicleDatabase::create(String const& vehicle_name, Json const& extra_config) const {
    auto config_pair = m_vehicles.find_ref(vehicle_name);
    if (!config_pair)
        return std::unexpected(
            VehicleDatabaseException::format("No such vehicle named '{}'", vehicle_name));
    auto const& [path, config] = config_pair->get();
    return Vehicle::create(m_root, config, path, extra_config);
}

std::expected<ByteArray, StarException>
VehicleDatabase::net_store(Vehicle const& vehicle, NetCompatibilityRules rules) const {
    DataStreamBuffer ds;
    ds.set_stream_compatibility_version(rules);
    auto name = json_detail::string_field(vehicle.base_config(), "name");
    if (!name)
        return std::unexpected(std::move(name.error()));
    if (auto result = ds.write(name->get()); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.write(vehicle.dynamic_config()); !result)
        return std::unexpected(std::move(result.error()));
    return ds.take_data();
}

std::expected<std::shared_ptr<Vehicle>, StarException>
VehicleDatabase::net_load(ByteArray const& net_store, NetCompatibilityRules rules) const {
    DataStreamReader ds(net_store.span());
    ds.set_stream_compatibility_version(rules);
    auto name = ds.read<String>();
    if (!name)
        return std::unexpected(std::move(name.error()));
    auto dynamic_config = ds.read<Json>();
    if (!dynamic_config)
        return std::unexpected(std::move(dynamic_config.error()));
    return create(*name, *dynamic_config);
}

std::expected<Json, StarException> VehicleDatabase::disk_store(Vehicle const& vehicle) const {
    auto name = json_detail::string_field(vehicle.base_config(), "name");
    if (!name)
        return std::unexpected(std::move(name.error()));
    auto state = vehicle.disk_store();
    if (!state)
        return std::unexpected(std::move(state.error()));
    return JsonObject{{"name", name->get()},
                      {"dynamicConfig", vehicle.dynamic_config()},
                      {"state", std::move(*state)}};
}

std::expected<std::shared_ptr<Vehicle>, StarException>
VehicleDatabase::disk_load(Json const& disk_store) const {
    return m_rebuilder
        ->load_with_repair(disk_store,
                           [&database = *this](Json const& store)
                               -> std::expected<std::shared_ptr<Vehicle>, StarException> {
                               auto name = json_detail::string_field(store, "name");
                               if (!name)
                                   return std::unexpected(std::move(name.error()));
                               auto config = json_detail::require_field(store, "dynamicConfig");
                               if (!config)
                                   return std::unexpected(std::move(config.error()));
                               auto candidate = database.create(name->get(), config->get());
                               if (!candidate)
                                   return std::unexpected(std::move(candidate.error()));
                               auto state = json_detail::require_field(store, "state");
                               if (!state)
                                   return std::unexpected(std::move(state.error()));
                               if (auto loaded = (*candidate)->disk_load(state->get()); !loaded)
                                   return std::unexpected(std::move(loaded.error()));
                               return candidate;
                           });
}

}  // namespace Star
