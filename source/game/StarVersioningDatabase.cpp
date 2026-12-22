import star.json;
import star.json_extra;
import star.ordered_map;
import star.game_types;
import star.color;
import star.bi_map;
import star.random;
import star.weighted_pool;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.data_stream_extra;
import star.data_stream_devices;
import star.format;
import star.output_proxy;
import star.file;
import star.logging;
import star.io_device;
import star.ref_ptr;
import star.parametric_function;
import star.multi_array_interpolator;
import star.multi_table;
import star.listener;
import std;
import star.optional;
import star.string;
import star.lua;
import star.lua_root;
import star.version;
import star.celestial_coordinate;
import star.sky_types;
import star.animation;
import star.particle;
import star.weather_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.celestial_types;
import star.utility_lua_bindings;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.content_runtime;
import star.resource_graph;
import star.root;
import star.item_database;
import star.stored_functions;
import star.versioning_database;
import star.root_lua_bindings;
import star.npc_database;
import star.celestial_database;
import star.byte_array;
import star.algorithm;

namespace Star {
std::string_view const VersionedJson::MAGIC = "SBVJ01";
std::size_t const VersionedJson::MAGIC_STRING_SIZE = 6;
VersionNumber const VersionedJson::SUB_VERSIONING = 1;

namespace {

std::expected<VersionNumber, StarException> json_version(Json const& value) {
    auto number = value.exact_int();
    if (number && std::in_range<VersionNumber>(*number))
        return static_cast<VersionNumber>(*number);
    if (number)
        return std::unexpected(
            VersionedJsonException::format("Version {} is outside the unsigned 32-bit range",
                                           *number));
    if (value.is_type(Json::Type::Float))
        return std::unexpected(
            VersionedJsonException::format("Expected an unsigned 32-bit integer version, got {}",
                                           *value.as<double>()));
    return std::unexpected(
        VersionedJsonException::format("Expected an unsigned 32-bit integer version, got {}",
                                       value.type_name()));
}

std::expected<VersionNumber, StarException> filename_version(String const& token) {
    auto const& text = token.utf8();
    VersionNumber number{};
    auto end = text.data() + text.size();
    auto parsed = std::from_chars(text.data(), end, number);
    if (parsed.ec != std::errc{} || parsed.ptr != end)
        return std::unexpected(
            VersioningDatabaseException::format("Invalid version number '{}'", token));
    return number;
}

std::expected<std::optional<VersionNumber>, StarException> optional_version(Json const& source,
                                                                            String const& key) {
    auto field = source.find(key);
    if (!field)
        return std::unexpected(std::move(field.error()));
    if (!*field || (*field)->get().is_null())
        return std::optional<VersionNumber>{};
    return json_version((*field)->get()).transform([](VersionNumber v) {
        return std::optional{v};
    });
}

JsonObject encode_versions(StringMap<VersionNumber> const& versions) {
    JsonObject result;
    for (auto const& [name, version] : versions)
        result.set(name, version);
    return result;
}

std::expected<void, StarException> merge_versions(Json const& source,
                                                  StringMap<VersionNumber>& versions) {
    auto entries = source.object_ref();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    for (auto const& [name, value] : entries->get()) {
        auto version = json_version(value);
        if (!version)
            return std::unexpected(std::move(version.error()));
        versions[name] = *version;
    }
    return {};
}

}  // namespace

std::expected<VersionedJson, StarException> VersionedJson::read_file(String const& filename) {
    File file(filename);
    if (auto opened = file.open(IOMode::Read); !opened)
        return std::unexpected(std::move(opened.error()));
    DataStreamIODevice ds(file);
    auto magic = ds.read_bytes(MAGIC_STRING_SIZE);
    if (!magic)
        return std::unexpected(std::move(magic.error()));
    if (*magic != ByteArray(std::span<char const>(MAGIC)))
        return std::unexpected(
            IOException::format("Wrong magic bytes at start of versioned json file, expected '{}'",
                                MAGIC));
    return read_record(ds);
}

std::expected<VersionedJson, StarException> VersionedJson::read_record(DataStream& ds) {
    auto result = ds.read<VersionedJson>();
    if (!result)
        return std::unexpected(std::move(result.error()));
    auto subVersions = read_sub_versioning(ds, *result);
    if (!subVersions)
        return std::unexpected(std::move(subVersions.error()));
    return result;
}
std::expected<void, StarException> VersionedJson::write_file(VersionedJson const& versionedJson,
                                                             String const& filename) {
    DataStreamBuffer ds;
    auto magic = ds.write_data(std::span<char const>(MAGIC));
    if (!magic)
        return std::unexpected(std::move(magic.error()));
    if (auto written = versionedJson.write_record(ds); !written)
        return std::unexpected(std::move(written.error()));
    return File::overwrite_file_with_rename(ds.take_data(), filename);
}

std::expected<void, StarException> VersionedJson::write_record(DataStream& ds) const {
    auto written = ds.write(*this);
    if (!written)
        return std::unexpected(std::move(written.error()));
    return write_sub_versioning(ds, *this);
}
std::expected<void, StarException>
VersionedJson::write_sub_versioning(DataStream& ds, VersionedJson const& versionedJson) {
    auto version = ds.write(SUB_VERSIONING);
    if (!version)
        return std::unexpected(std::move(version.error()));
    return ds.write(JsonObject{{"subVersions", encode_versions(versionedJson.subVersions)}});
}
std::expected<void, StarException>
VersionedJson::read_sub_versioning(DataStream& ds, VersionedJson& versionedJson) {
    auto end = ds.at_end();
    if (!end)
        return std::unexpected(std::move(end.error()));
    if (*end)
        return {};
    VersionNumber extraVersioning = 0;
    auto version = ds.read(extraVersioning);
    // The historical reader tolerates an absent or unreadable optional trailer
    // version, but does not tolerate malformed metadata once version 1 is read.
    if (!version)
        return {};
    if (extraVersioning == SUB_VERSIONING) {
        auto source = ds.read<JsonObject>();
        if (!source)
            return std::unexpected(std::move(source.error()));
        auto metadata = source->get("subVersions");
        if (!metadata)
            return std::unexpected(std::move(metadata.error()));
        return merge_versions(metadata->get(), versionedJson.subVersions);
    }
    return {};
}
Json VersionedJson::to_json() const {
    return JsonObject{{"id", identifier},
                      {"version", version},
                      {"content", content},
                      {"subVersions", encode_versions(subVersions)}};
}
std::expected<VersionedJson, StarException> VersionedJson::from_json(Json const& source) {
    // Legacy '__' fields remain readable; modern fields take precedence.
    auto id = source.opt<String>("id");
    if (!id)
        return std::unexpected(std::move(id.error()));
    auto legacyId = source.opt<String>("__id");
    if (!legacyId)
        return std::unexpected(std::move(legacyId.error()));
    if (!*id)
        *id = std::move(*legacyId);
    auto version = optional_version(source, "version");
    if (!version)
        return std::unexpected(std::move(version.error()));
    auto legacyVersion = optional_version(source, "__version");
    if (!legacyVersion)
        return std::unexpected(std::move(legacyVersion.error()));
    if (!*version)
        *version = std::move(*legacyVersion);
    auto content = source.opt("content");
    if (!content)
        return std::unexpected(std::move(content.error()));
    auto legacyContent = source.opt("__content");
    if (!legacyContent)
        return std::unexpected(std::move(legacyContent.error()));
    if (!*content)
        *content = std::move(*legacyContent);
    StringMap<VersionNumber> subVersions;
    auto metadata = source.find("subVersions");
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    if (*metadata && !(*metadata)->get().is_null()) {
        if (auto merged = merge_versions((*metadata)->get(), subVersions); !merged)
            return std::unexpected(std::move(merged.error()));
    }
    if (!*id || !*version || !*content)
        return std::unexpected(
            VersionedJsonException("VersionedJson requires an identifier, version, and content"));
    return VersionedJson{std::move(**id), **version, std::move(**content), std::move(subVersions)};
}
bool VersionedJson::empty() const {
    return content.is_null();
}
std::expected<void, StarException>
VersionedJson::expect_identifier(String const& expectedIdentifier) const {
    if (identifier != expectedIdentifier)
        return std::unexpected(
            VersionedJsonException::
                format("VersionedJson identifier mismatch, expected '{}' but got '{}'",
                       expectedIdentifier, identifier));
    return {};
}
std::expected<std::reference_wrapper<DataStream>, StarException>
operator>>(DataStream& ds, VersionedJson& versionedJson) {
    auto id = ds.read(versionedJson.identifier);
    if (!id)
        return std::unexpected(std::move(id.error()));
    // Keep the legacy optional-version wire representation.
    auto version = ds.read<std::optional<VersionNumber>>();
    if (!version)
        return std::unexpected(std::move(version.error()));
    versionedJson.version = version->value_or(VersionNumber{});
    auto content = ds.read(versionedJson.content);
    if (!content)
        return std::unexpected(std::move(content.error()));
    // Older writers smuggled sub-version metadata into the payload.
    if (versionedJson.content.is_type(Json::Type::Object)) {
        auto metadata = versionedJson.content.find("subVersions");
        if (!metadata)
            return std::unexpected(std::move(metadata.error()));
        if (*metadata) {
            if (!(*metadata)->get().is_null()) {
                if (auto merged = merge_versions((*metadata)->get(), versionedJson.subVersions);
                    !merged)
                    return std::unexpected(std::move(merged.error()));
            }
            auto stripped = versionedJson.content.erase("subVersions");
            if (!stripped)
                return std::unexpected(std::move(stripped.error()));
            versionedJson.content = std::move(*stripped);
        }
    }
    return std::ref(ds);
}
std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& ds, VersionedJson const& versionedJson) {
    auto id = ds.write(versionedJson.identifier);
    if (!id)
        return std::unexpected(std::move(id.error()));
    auto version = ds.write(std::optional<VersionNumber>(versionedJson.version));
    if (!version)
        return std::unexpected(std::move(version.error()));
    auto content = ds.write(versionedJson.content);
    if (!content)
        return std::unexpected(std::move(content.error()));
    return std::ref(ds);
}

std::expected<std::shared_ptr<VersioningDatabase>, StarException>
VersioningDatabase::create(ResourceInputs<VersioningDatabase> const& inputs, Root& root) {
    auto result = std::shared_ptr<VersioningDatabase>(new VersioningDatabase(root));
    auto initialized = result->init_(inputs.get<Assets>());
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return result;
}
std::expected<void, StarException> VersioningDatabase::init_(Assets const& assets) {
    auto luaRoot = LuaRoot::create(root_);
    if (!luaRoot)
        return std::unexpected(std::move(luaRoot.error()));
    luaRoot_ = std::move(*luaRoot);
    auto configured = [&]() -> std::expected<void, StarException> {
        auto versions = assets.json("/versioning.config");
        if (!versions)
            return std::unexpected(std::move(versions.error()));
        return merge_versions(*versions, currentVersions_);
    }();
    if (!configured)
        return std::unexpected(assets.with_asset_context(std::move(configured.error()),
                                                         "/versioning.config",
                                                         "Loading versioning configuration"));
    auto subConfigured = [&]() -> std::expected<void, StarException> {
        auto subVersions = assets.json("/versioning/subVersioning.config");
        if (!subVersions)
            return std::unexpected(std::move(subVersions.error()));
        auto subEntries = subVersions->iterate_object();
        if (!subEntries)
            return std::unexpected(std::move(subEntries.error()));
        for (auto const& pair : *subEntries) {
            StringMap<VersionNumber> versions;
            if (auto merged = merge_versions(pair.second, versions); !merged)
                return merged;
            if (!versions.empty())
                currentSubVersions_.try_emplace(pair.first, std::move(versions));
        }
        return {};
    }();
    if (!subConfigured)
        return std::unexpected(assets.with_asset_context(std::move(subConfigured.error()),
                                                         "/versioning/subVersioning.config",
                                                         "Loading sub-versioning configuration"));
    auto scripts = assets.scan("/versioning/", ".lua");
    if (!scripts)
        return std::unexpected(std::move(scripts.error()));
    for (auto const& script : *scripts) {
        auto parse = [&]() -> std::expected<void, StarException> {
            auto parts = File::base_name(script).split_any("_.");
            if (!parts)
                return std::unexpected(std::move(parts.error()));
            if (parts->size() != 4 && parts->size() != 6)
                return std::unexpected(VersioningDatabaseException::
                                           format("Script file '{}' filename not of the form "
                                                  "<identifier>_<fromversion>_<toversion>.lua or "
                                                  "<identifier>_<atVersion>_<subIdentifier>_<"
                                                  "fromSubVersion>_<toSubVersion>.lua",
                                                  script));
            auto identifier = (*parts)[0].to_lower();
            if (!identifier)
                return std::unexpected(std::move(identifier.error()));
            auto firstVersion = filename_version((*parts)[1]);
            if (!firstVersion)
                return std::unexpected(std::move(firstVersion.error()));
            if (parts->size() == 4) {
                auto toVersion = filename_version((*parts)[2]);
                if (!toVersion)
                    return std::unexpected(std::move(toVersion.error()));
                versionUpdateScripts_[*identifier].push_back({script, *firstVersion, *toVersion});
            } else {
                auto subIdentifier = (*parts)[2].to_lower();
                if (!subIdentifier)
                    return std::unexpected(std::move(subIdentifier.error()));
                auto fromVersion = filename_version((*parts)[3]);
                if (!fromVersion)
                    return std::unexpected(std::move(fromVersion.error()));
                auto toVersion = filename_version((*parts)[4]);
                if (!toVersion)
                    return std::unexpected(std::move(toVersion.error()));
                subVersionUpdateScripts_[*identifier][*firstVersion][*subIdentifier].push_back(
                    {script, *fromVersion, *toVersion});
            }
            return {};
        }();
        if (!parse)
            return std::unexpected(
                VersioningDatabaseException(Star::format("Error parsing version information from "
                                                         "versioning script '{}'",
                                                         script),
                                            assets.with_asset_context(std::move(parse.error()),
                                                                      script,
                                                                      "Parsing versioning "
                                                                      "script filename")));
    }
    // Preserve the existing stable selection order for matching upgrades.
    auto order = [](VersionUpdateScript const& lhs, VersionUpdateScript const& rhs) {
        if (lhs.fromVersion != rhs.fromVersion)
            return lhs.fromVersion < rhs.fromVersion;
        return lhs.toVersion < rhs.toVersion;
    };
    for (auto&& pair : versionUpdateScripts_)
        pair.second.sort(order);
    for (auto&& pair : subVersionUpdateScripts_)
        for (auto&& version : pair.second)
            for (auto&& scripts : version.second)
                scripts.second.sort(order);
    return {};
}
std::expected<VersionedJson, StarException>
VersioningDatabase::make_current_versioned_json(String const& identifier,
                                                Json const& content) const {
    auto version = currentVersions_.get(identifier);
    if (!version)
        return std::unexpected(std::move(version.error()));
    return VersionedJson{identifier, version->get(), content,
                         currentSubVersions_.value(identifier)};
}
// A removed mod's versions are opaque metadata. Only installed identifiers
// participate in migration; an absent version starts at zero.
static auto first_sub_version_mismatch(StringMap<VersionNumber> const& saved,
                                       StringMap<VersionNumber> const& required) {
    auto entry = required.begin();
    while (entry != required.end() && saved.value(entry->first) == entry->second)
        ++entry;
    return entry;
}
std::expected<bool, StarException>
VersioningDatabase::versioned_json_current(VersionedJson const& json) const {
    auto version = currentVersions_.get(json.identifier);
    if (!version)
        return std::unexpected(std::move(version.error()));
    if (json.version != version->get())
        return false;
    auto required = currentSubVersions_.find_ref(json.identifier);
    return !required ||
           first_sub_version_mismatch(json.subVersions, required->get()) == required->get().end();
}

class VersioningDatabase::Migration {
public:
    Migration(VersioningDatabase const& database,
              std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog)
        : database_(database),
          itemCatalog_(itemCatalog),
          binding_(database.root_.content().pin()),
          lock_(database.luaMutex_, std::defer_lock) {
        lock_with_diagnostics(lock_);
    }

    ~Migration() {
        // Shared Lua library tables can retain callback closures beyond one context.
        lifetime_.request_stop();
    }

    [[nodiscard]] std::expected<Json, StarException> invoke(String const& script,
                                                            Json const& content) {
        auto context = database_.luaRoot_->create_context();
        if (!context)
            return std::unexpected(std::move(context.error()));
        auto previousRoot = context->get("root");
        if (!previousRoot)
            return std::unexpected(std::move(previousRoot.error()));
        auto previousVersioning = context->get("versioning");
        if (!previousVersioning)
            return std::unexpected(std::move(previousVersioning.error()));
        auto invoked = run_script_(*context, script, content);
        // Both restorations run even if script execution or one restoration fails.
        auto restoredRoot = context->set("root", *previousRoot);
        auto restoredVersioning = context->set("versioning", *previousVersioning);
        if (!restoredRoot)
            return std::unexpected(std::move(restoredRoot.error()));
        if (!restoredVersioning)
            return std::unexpected(std::move(restoredVersioning.error()));
        return invoked;
    }
private:
    template <typename Factory>
    [[nodiscard]] std::expected<void, StarException>
    install_callbacks_(LuaContext const& context, String const& name,
                       std::optional<LuaCallbacks>& cached, Factory&& create) {
        if (!cached) {
            auto callbacks = create();
            if (!callbacks)
                return std::unexpected(std::move(callbacks.error()));
            cached.emplace(std::move(*callbacks));
        }
        // Reuse definitions, not Lua closures: each installation copies the callable
        // into this context's own callback table, so mutable captures stay independent.
        return context.set_callbacks(name, *cached, lifetime_.get_token());
    }

    [[nodiscard]] std::expected<Json, StarException>
    run_script_(LuaContext& context, String const& script, Json const& content);
    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_celestial_callbacks_();
    [[nodiscard]] std::expected<LuaCallbacks, StarException> make_versioning_callbacks_() const;

    VersioningDatabase const& database_;
    std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog_;
    // Script bodies reload independently of the filename index. Keep the entire chain, including
    // nested Lua callbacks, on the caller's generation.
    ContentBinding binding_;
    std::shared_ptr<Assets const> assets_;
    std::unique_lock<std::recursive_mutex> lock_;
    std::stop_source lifetime_;
    std::shared_ptr<CelestialMasterDatabase> celestialDatabase_;
    std::optional<LuaCallbacks> rootCallbacks_;
    std::optional<LuaCallbacks> utilityCallbacks_;
    std::optional<LuaCallbacks> celestialCallbacks_;
    std::optional<LuaCallbacks> versioningCallbacks_;
};

std::expected<Json, StarException> VersioningDatabase::Migration::run_script_(LuaContext& context,
                                                                              String const& script,
                                                                              Json const& content) {
    auto removed = context.remove("root");
    if (!removed)
        return std::unexpected(std::move(removed.error()));
    removed = context.remove("versioning");
    if (!removed)
        return std::unexpected(std::move(removed.error()));

    auto& root = database_.root_;
    auto installed = install_callbacks_(context, "root", rootCallbacks_, [&] {
        return lua_bindings::make_root_callbacks(root, itemCatalog_);
    });
    if (!installed)
        return std::unexpected(std::move(installed.error()));
    installed = install_callbacks_(context, "sb", utilityCallbacks_, [&] {
        return lua_bindings::make_utility_callbacks(root.random(), root.logger(), root.log_map());
    });
    if (!installed)
        return std::unexpected(std::move(installed.error()));
    installed = install_callbacks_(context, "celestial", celestialCallbacks_,
                                   [&] { return make_celestial_callbacks_(); });
    if (!installed)
        return std::unexpected(std::move(installed.error()));
    installed = install_callbacks_(context, "versioning", versioningCallbacks_,
                                   [&] { return make_versioning_callbacks_(); });
    if (!installed)
        return std::unexpected(std::move(installed.error()));

    if (!assets_) {
        auto assets = binding_.snapshot().get<Assets>();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        assets_ = std::move(*assets);
    }
    auto bytes = assets_->bytes(script);
    if (!bytes)
        return std::unexpected(std::move(bytes.error()));
    auto loaded = context.load(**bytes, script);
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    return context.invoke_path<Json>("update", content);
}

std::expected<LuaCallbacks, StarException>
VersioningDatabase::Migration::make_celestial_callbacks_() {
    LuaCallbacks callbacks;
    auto registered =
        callbacks
            .register_callback("parameters",
                               [this](
                                   Json const& coordinate) -> std::expected<Json, StarException> {
                                   auto coord = CelestialCoordinate::create(coordinate);
                                   if (!coord)
                                       return std::unexpected(std::move(coord.error()));
                                   if (!celestialDatabase_) {
                                       auto created =
                                           CelestialMasterDatabase::create(database_.root_);
                                       if (!created)
                                           return std::unexpected(std::move(created.error()));
                                       celestialDatabase_ = std::move(*created);
                                   }
                                   auto parameters = celestialDatabase_->parameters(*coord);
                                   if (!parameters)
                                       return std::unexpected(std::move(parameters.error()));
                                   if (!*parameters)
                                       return std::unexpected(VersioningDatabaseException(
                                           "Missing celestial parameters in versioning script"));
                                   return (*parameters)->disk_store();
                               });
    if (!registered)
        return std::unexpected(std::move(registered.error()));
    return callbacks;
}

std::expected<VersionedJson, StarException>
VersioningDatabase::update_versioned_json(VersionedJson const& json) const {
    return update_versioned_json(json, std::nullopt);
}
std::expected<VersionedJson, StarException> VersioningDatabase::update_versioned_json(
    VersionedJson const& input,
    std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog) const {
    auto target = currentVersions_.maybe(input.identifier);
    if (!target)
        return std::unexpected(
            VersioningDatabaseException::
                format("Versioned JSON has an unregistered identifier '{}'", input.identifier));
    if (input.version > *target)
        return std::unexpected(
            VersioningDatabaseException::format("VersionedJson with identifier '{}' and version {} "
                                                "is newer than current version of {}, cannot load",
                                                input.identifier, input.version, *target));
    auto required = currentSubVersions_.find_ref(input.identifier);
    if (input.version == *target &&
        (!required ||
         first_sub_version_mismatch(input.subVersions, required->get()) == required->get().end()))
        return input;

    VersionedJson result = input;
    auto identifier = input.identifier.to_lower();
    if (!identifier)
        return std::unexpected(std::move(identifier.error()));
    std::optional<Migration> migration;
    auto subScripts = subVersionUpdateScripts_.find_ref(*identifier);
    auto applyScript =
        [&](VersionUpdateScript const& script) -> std::expected<void, StarException> {
        if (!migration)
            migration.emplace(*this, itemCatalog);
        auto content = migration->invoke(script.script, result.content);
        if (!content)
            return std::unexpected(
                VersioningDatabaseException(Star::format("Error upgrading '{}' at version {} using "
                                                         "'{}'",
                                                         input.identifier, result.version,
                                                         script.script),
                                            std::move(content.error())));
        if (!*content)
            return std::unexpected(
                VersioningDatabaseException::
                    format("Conversion script '{}' for '{}' returned null (un-upgradeable)",
                           script.script, input.identifier));
        result.content = std::move(*content);
        return root_.logger().debug("Brought versionedJson '{}' forward using '{}'",
                                    input.identifier, script.script);
    };
    auto applySubVersions = [&]() -> std::expected<void, StarException> {
        if (!required || !subScripts)
            return {};
        auto groups = subScripts->get().find_ref(result.version);
        if (!groups)
            return {};
        for (auto const& [name, scripts] : groups->get()) {
            auto wanted = required->get().maybe(name);
            if (!wanted)
                continue;
            auto current = result.subVersions.value(name);
            for (auto const& script : scripts) {
                if (current >= *wanted)
                    break;
                if (script.fromVersion != current || script.toVersion > *wanted)
                    continue;
                auto applied = applyScript(script);
                if (!applied)
                    return applied;
                current = result.subVersions[name] = script.toVersion;
            }
        }
        return {};
    };

    auto applied = applySubVersions();
    if (!applied)
        return std::unexpected(std::move(applied.error()));
    if (auto scripts = versionUpdateScripts_.find_ref(*identifier)) {
        for (auto const& script : scripts->get()) {
            if (result.version >= *target)
                break;
            if (script.fromVersion != result.version || script.toVersion > *target)
                continue;
            applied = applyScript(script);
            if (!applied)
                return std::unexpected(std::move(applied.error()));
            result.version = script.toVersion;
            applied = applySubVersions();
            if (!applied)
                return std::unexpected(std::move(applied.error()));
        }
    }
    if (result.version != *target)
        return std::unexpected(
            VersioningDatabaseException::
                format("Could not bring VersionedJson '{}' from version {} to {}, reached {}",
                       input.identifier, input.version, *target, result.version));
    if (required) {
        auto missing = first_sub_version_mismatch(result.subVersions, required->get());
        if (missing != required->get().end())
            return std::unexpected(
                VersioningDatabaseException::format("VersionedJson '{}' at version {} requires sub "
                                                    "identifier '{}' version {}, reached {}",
                                                    input.identifier, result.version,
                                                    missing->first, missing->second,
                                                    result.subVersions.value(missing->first)));
    }
    return result;
}
std::expected<Json, StarException>
VersioningDatabase::load_versioned_json(VersionedJson const& json,
                                        String const& expectedIdentifier) const {
    return load_versioned_json(json, expectedIdentifier, std::nullopt);
}
std::expected<Json, StarException> VersioningDatabase::load_versioned_json(
    VersionedJson const& json, String const& expectedIdentifier,
    std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog) const {
    return load_versioned_json(json, expectedIdentifier, itemCatalog, std::nullopt);
}
std::expected<Json, StarException> VersioningDatabase::load_versioned_json(
    VersionedJson const& json, String const& expectedIdentifier,
    std::optional<std::reference_wrapper<ItemDatabase const>> itemCatalog,
    std::optional<std::reference_wrapper<bool>> migrationUsed) const {
    auto identifier = json.expect_identifier(expectedIdentifier);
    if (!identifier)
        return std::unexpected(std::move(identifier.error()));
    auto current = versioned_json_current(json);
    if (!current)
        return std::unexpected(std::move(current.error()));
    if (*current)
        return json.content;
    auto updated = update_versioned_json(json, itemCatalog);
    if (!updated)
        return std::unexpected(std::move(updated.error()));
    if (migrationUsed)
        migrationUsed->get() = true;
    return std::move(updated->content);
}
std::expected<LuaCallbacks, StarException>
VersioningDatabase::Migration::make_versioning_callbacks_() const {
    LuaCallbacks callbacks;
    auto registered =
        callbacks
            .register_callback("loadVersionedJson",
                               [&database = database_,
                                itemCatalog = itemCatalog_](String const& storagePath)
                                   -> std::expected<Json, StarException> {
                                   auto loaded = [&]() -> std::expected<Json, StarException> {
                                       auto filePath = File::full_path(
                                           database.root_.to_storage_path(storagePath));
                                       if (!filePath)
                                           return std::unexpected(std::move(filePath.error()));
                                       auto basePath =
                                           File::full_path(database.root_.to_storage_path("."));
                                       if (!basePath)
                                           return std::unexpected(std::move(basePath.error()));
                                       auto withinStorage = filePath->starts_with(*basePath);
                                       if (!withinStorage)
                                           return std::unexpected(std::move(withinStorage.error()));
                                       if (!*withinStorage)
                                           return std::unexpected(VersioningDatabaseException(
                                               "Cannot load external VersionedJson outside of the "
                                               "Root storage path"));
                                       auto file = VersionedJson::read_file(*filePath);
                                       if (!file)
                                           return std::unexpected(std::move(file.error()));
                                       auto updated =
                                           database.update_versioned_json(*file, itemCatalog);
                                       if (!updated)
                                           return std::unexpected(std::move(updated.error()));
                                       return std::move(updated->content);
                                   }();
                                   if (!loaded && loaded.error().is<IOException>()) {
                                       auto logged =
                                           database.root_.logger()
                                               .debug("Unable to load versioned JSON file {} in "
                                                      "versioning script: {}",
                                                      storagePath,
                                                      Star::output_exception(ExceptionDiagnostic(
                                                                                 loaded.error()),
                                                                             false));
                                       if (!logged)
                                           return std::unexpected(std::move(logged.error()));
                                       return Json();
                                   }
                                   return loaded;
                               });
    if (!registered)
        return std::unexpected(std::move(registered.error()));
    return callbacks;
}
}  // namespace Star
