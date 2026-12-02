module;
import star.byte_array;

import std;
import star.string;
import star.format;
import star.json;
import star.net_compatibility;

namespace Star {

class Root;
class Rebuilder;
class Vehicle;

struct VehicleDatabaseExceptionTag {
    static constexpr std::string_view name() {
        return "VehicleDatabaseException";
    }
};
using VehicleDatabaseException = StarError<VehicleDatabaseExceptionTag, StarException>;

class VehicleDatabase {
public:
    [[nodiscard]] static std::expected<std::shared_ptr<VehicleDatabase>, StarException>
    create(Root& root);

    [[nodiscard]] std::expected<std::shared_ptr<Vehicle>, StarException>
    create(String const& vehicle_name, Json const& extra_config = Json()) const;

    [[nodiscard]] std::expected<ByteArray, StarException>
    net_store(Vehicle const& vehicle, NetCompatibilityRules rules) const;
    [[nodiscard]] std::expected<std::shared_ptr<Vehicle>, StarException>
    net_load(ByteArray const& net_store, NetCompatibilityRules rules) const;

    [[nodiscard]] std::expected<Json, StarException> disk_store(Vehicle const& vehicle) const;
    [[nodiscard]] std::expected<std::shared_ptr<Vehicle>, StarException>
    disk_load(Json const& disk_store) const;
private:
    explicit VehicleDatabase(Root& root) : m_root(root) {}
    Root& m_root;

    StringMap<std::pair<String, Json>> m_vehicles;

    std::shared_ptr<Rebuilder> m_rebuilder;
};

}  // namespace Star

export module star.vehicle_database;

export namespace Star {
using ::Star::VehicleDatabaseExceptionTag;
using ::Star::VehicleDatabaseException;
using ::Star::Rebuilder;
using ::Star::Vehicle;
using ::Star::VehicleDatabase;
}  // namespace Star
