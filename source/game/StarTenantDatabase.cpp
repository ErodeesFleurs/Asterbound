import std;
import star.asset_path;
import star.assets;
import star.format;
import star.json;
import star.json_extra;
import star.logging;
import star.root;
import star.string;
import star.tenant_database;

namespace Star {

namespace {

std::expected<void, StarException> validate_spawn(Json const& json) {
    auto spawn = json_detail::string_field(json, "spawn");
    if (!spawn)
        return std::unexpected(std::move(spawn.error()));
    if (auto type = json_detail::string_field(json, "type"); !type)
        return std::unexpected(std::move(type.error()));
    if (auto level = json.opt_float("level"); !level)
        return std::unexpected(std::move(level.error()));
    // Optional overrides accept any JSON value and remain in the original config.
    if (spawn->get() == "monster")
        return {};
    if (spawn->get() != "npc")
        return std::unexpected(
            TenantException::format("Unknown tenant spawn type '{}'", spawn->get()));

    auto species = json_detail::require_field(json, "species");
    if (!species)
        return std::unexpected(std::move(species.error()));
    if (species->get().is_type(Json::Type::Array)) {
        auto array = species->get().array_ref();
        if (!array)
            return std::unexpected(std::move(array.error()));
        for (auto const& entry : array->get()) {
            if (auto value = entry.string_ref(); !value)
                return std::unexpected(std::move(value.error()));
        }
    } else if (auto value = species->get().string_ref(); !value) {
        return std::unexpected(std::move(value.error()));
    }
    return {};
}

}  // namespace

TenantDatabase::TenantDatabase(ConstructionKey, Root& root)
    : root_(root), tenantCache_(root.random()) {}

std::expected<std::shared_ptr<TenantDatabase>, StarException> TenantDatabase::create(Root& root) {
    auto result = std::make_shared<TenantDatabase>(ConstructionKey{}, root);
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto files = (*assets)->scan_extension("tenant");
    if (!files)
        return std::unexpected(std::move(files.error()));
    auto queued = (*assets)->queue_jsons(files->get());
    if (!queued)
        return std::unexpected(std::move(queued.error()));
    for (auto const& assetFile : files->get()) {
        auto const& file = assetFile.string();
        auto name = (*assets)->json(file).and_then(
            [](Json const& config) { return config.get_string("name"); });
        if (!name) {
            auto logged =
                root.logger()
                    .error_exception(Star::format("Error loading tenant file {}", file),
                                     ExceptionDiagnostic(
                                         (*assets)->with_asset_context(std::move(name.error()),
                                                                       file, "Loading tenant")));
            if (!logged)
                return std::unexpected(std::move(logged.error()));
            continue;
        }
        auto [entry, inserted] = result->paths_.try_emplace(std::move(*name), file);
        if (!inserted) {
            auto logged = root.logger().error("Tenant {} defined twice, second time from {}",
                                              entry->first, file);
            if (!logged)
                return std::unexpected(std::move(logged.error()));
        }
    }
    return result;
}

void TenantDatabase::cleanup() {
    std::lock_guard locker(cacheMutex_);
    tenantCache_.cleanup();
}

std::expected<std::reference_wrapper<TenantDatabase::CachedTenant>, StarException>
TenantDatabase::cached_tenant_locked_(String const& name) const {
    auto load = [this](String const& key) -> std::expected<CachedTenant, StarException> {
        auto path = paths_.find_ref(key);
        if (!path)
            return std::unexpected(TenantException::format("No such tenant named '{}'", key));
        auto assets = root_.assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto const& file = path->get();
        auto parsed = (*assets)->json(file).and_then(parse_tenant_);
        if (!parsed)
            return std::unexpected(TenantException(
                Star::format("Error loading tenant '{}'", file),
                (*assets)->with_asset_context(std::move(parsed.error()), file, "Loading tenant")));
        return parsed;
    };
    return tenantCache_.get(name, load);
}

std::expected<Json, StarException> TenantDatabase::tenant_config(String const& name) const {
    std::lock_guard lock(cacheMutex_);
    auto tenant = cached_tenant_locked_(name);
    if (!tenant)
        return std::unexpected(std::move(tenant.error()));
    return tenant->get().config;
}

std::expected<JsonArray, StarException>
TenantDatabase::get_matching_tenants(StringMap<unsigned> const& colonyTags) const {
    JsonArray matchingTenants;
    for (auto const& [name, path] : paths_) {
        std::lock_guard lock(cacheMutex_);
        auto tenant = cached_tenant_locked_(name);
        if (!tenant)
            return std::unexpected(std::move(tenant.error()));
        auto const& [config, criteria] = tenant->get();
        if (std::ranges::all_of(criteria, [&](auto const& entry) {
                return colonyTags.value(entry.first, 0) >= entry.second;
            }))
            matchingTenants.push_back(config);
    }
    return matchingTenants;
}

std::expected<TenantDatabase::CachedTenant, StarException>
TenantDatabase::parse_tenant_(Json config) {
    if (auto name = json_detail::string_field(config, "name"); !name)
        return std::unexpected(std::move(name.error()));
    if (auto priority = config.get_float("priority"); !priority)
        return std::unexpected(std::move(priority.error()));
    auto criteriaConfig = json_detail::require_field(config, "colonyTagCriteria").and_then(
        [](auto field) { return field.get().object_ref(); });
    if (!criteriaConfig)
        return std::unexpected(std::move(criteriaConfig.error()));
    StringMap<unsigned> criteria;
    criteria.reserve(criteriaConfig->get().size());
    for (auto const& [tag, value] : criteriaConfig->get()) {
        auto count = value.to_uint();
        if (!count)
            return std::unexpected(std::move(count.error()));
        criteria.try_emplace(tag, static_cast<unsigned>(*count));
    }
    auto tenants = json_detail::require_field(config, "tenants").and_then(
        [](auto field) { return field.get().array_ref(); });
    if (!tenants)
        return std::unexpected(std::move(tenants.error()));
    for (auto const& spawn : tenants->get()) {
        if (auto valid = validate_spawn(spawn); !valid)
            return std::unexpected(std::move(valid.error()));
    }
    auto rent = config.find("rent");
    if (!rent)
        return std::unexpected(std::move(rent.error()));
    if (*rent && !(*rent)->get().is_null()) {
        auto const& rentConfig = (*rent)->get();
        auto period = json_detail::require_field(rentConfig, "periodRange").and_then(
            [](auto field) { return json_to_vec2f(field.get()); });
        if (!period)
            return std::unexpected(std::move(period.error()));
        if (auto pool = json_detail::string_field(rentConfig, "pool"); !pool)
            return std::unexpected(std::move(pool.error()));
    }
    return CachedTenant{std::move(config), std::move(criteria)};
}

}  // namespace Star
