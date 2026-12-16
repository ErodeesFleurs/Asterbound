module;
import std;
import star.string;
import star.map;
import star.format;
import star.json;
import star.resource_graph;
import star.ttl_cache;

namespace Star {

class Assets;
class Logger;
class RandomService;

struct TenantExceptionTag {
    static constexpr std::string_view name() {
        return "TenantException";
    }
};
using TenantException = StarError<TenantExceptionTag, StarException>;

class TenantDatabase {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    TenantDatabase(ConstructionKey, std::shared_ptr<Assets const> assets, RandomService& random)
        : assets_(std::move(assets)),
          tenantCache_(random) {}
    [[nodiscard]] static std::expected<std::shared_ptr<TenantDatabase>, StarException>
    create(ResourceInputs<TenantDatabase> const& inputs, Logger& logger, RandomService& random);

    void cleanup();

    [[nodiscard]] std::expected<Json, StarException> tenant_config(String const& name) const;

    // Matching configs are returned in tenant name order.
    [[nodiscard]] std::expected<JsonArray, StarException>
    get_matching_tenants(StringMap<unsigned> const& colonyTags) const;
private:
    struct CachedTenant {
        Json config;
        StringMap<unsigned> criteria;
    };

    [[nodiscard]] static std::expected<CachedTenant, StarException> parse_tenant_(Json config);
    [[nodiscard]] std::expected<std::reference_wrapper<CachedTenant>, StarException>
    cached_tenant_locked_(String const& name) const;

    std::shared_ptr<Assets const> assets_;
    Map<String, String> paths_;
    mutable std::mutex cacheMutex_;
    mutable HashTtlCache<String, CachedTenant> tenantCache_;
};

}  // namespace Star

export module star.tenant_database;

export namespace Star {
using ::Star::TenantDatabase;
using ::Star::TenantExceptionTag;
using ::Star::TenantException;
}  // namespace Star
