module;
import std;
import star.string;
import star.map;
import star.format;
import star.json;

import star.ttl_cache;

namespace Star {

class Root;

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
    TenantDatabase(ConstructionKey, Root& root);
    [[nodiscard]] static std::expected<std::shared_ptr<TenantDatabase>, StarException>
    create(Root& root);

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

    Root& root_;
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
