module;
import star.byte_array;

import std;
import star.string;
import star.format;
import star.json;
import star.net_compatibility;
import star.resource_graph;

namespace Star {

class Root;
class Rebuilder;
class Vehicle;
struct AssetOrigin;

struct VehicleDatabaseExceptionTag {
    static constexpr std::string_view name() {
        return "VehicleDatabaseException";
    }
};
using VehicleDatabaseException = StarError<VehicleDatabaseExceptionTag, StarException>;

class VehicleDatabase {
public:
    [[nodiscard]] static std::expected<std::shared_ptr<VehicleDatabase>, StarException>
    create(ResourceInputs<VehicleDatabase> const& inputs, Root& root);

    [[nodiscard]] std::expected<std::shared_ptr<Vehicle>, StarException>
    create(String const& vehicleName, Json extraConfig = {}) const;

    [[nodiscard]] std::expected<std::shared_ptr<Vehicle>, StarException>
    net_load(ByteArray const& netStore, NetCompatibilityRules rules) const;

    [[nodiscard]] std::expected<Json, StarException> disk_store(Vehicle const& vehicle) const;
    [[nodiscard]] std::expected<std::shared_ptr<Vehicle>, StarException>
    disk_load(Json const& diskStore) const;
private:
    explicit VehicleDatabase(Root& root) : root_(root) {}
    [[nodiscard]] std::expected<std::shared_ptr<Vehicle>, StarException>
    load_disk_candidate_(Json const& store) const;

    Root& root_;

    struct Definition {
        String path;
        Json config;
        std::shared_ptr<AssetOrigin const> origin;
    };
    StringMap<Definition> vehicles_;

    std::shared_ptr<Rebuilder> rebuilder_;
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
