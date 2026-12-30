import std;
import star.asset_path;
import star.assets;
import star.format;
import star.json;
import star.json_extra;
import star.json_schema;
import star.map;
import star.status_effect_database;
import star.status_types;
import star.string;

namespace Star {

namespace {

std::expected<UniqueStatusEffectConfig, StarException> parse_unique_effect(Json const& config,
                                                                           String const& path) {
    using namespace json_fields;
    using C = UniqueStatusEffectConfig;
    constexpr auto ASSET_PATH = [](Json const& value, String const& source) {
        return value.string_ref().transform(
            [&](auto text) { return AssetPath::relative_to(source, text.get()); });
    };
    constexpr auto SCRIPTS = [](Json const& value,
                                String const& source) -> std::expected<StringList, StarException> {
        auto entries = value.array_ref();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        StringList paths;
        paths.reserve(entries->get().size());
        for (auto const& entry : entries->get()) {
            auto script = entry.string_ref();
            if (!script)
                return std::unexpected(std::move(script.error()));
            paths.push_back(AssetPath::relative_to(source, script->get()));
        }
        return paths;
    };
    constexpr auto SCRIPT_DELTA = [](Json const& value) -> std::expected<unsigned, StarException> {
        auto delta = value.as<std::uint64_t>();
        if (!delta)
            return std::unexpected(std::move(delta.error()));
        if (!std::in_range<unsigned>(*delta))
            return std::unexpected(JsonException::format("scriptDelta must be between 0 and {}",
                                                         std::numeric_limits<unsigned>::max()));
        return static_cast<unsigned>(*delta);
    };
    static constexpr auto SPEC =
        json_read_schema(read_required("name", &C::name),
                         read_optional("blockingStat", &C::blockingStat),
                         read_default_if_missing("effectConfig", &C::effectConfig,
                                                 [](C const&) {
                                                     static Json const emptyConfig = JsonObject{};
                                                     return emptyConfig;
                                                 }),
                         read_defaulted("defaultDuration", &C::defaultDuration, 0.0f),
                         read_if_present("scripts", &C::scripts, SCRIPTS),
                         read_defaulted("scriptDelta", &C::scriptDelta, 1u, SCRIPT_DELTA),
                         read_optional("animationConfig", &C::animationConfig, ASSET_PATH),
                         read_defaulted("label", &C::label, {}),
                         read_defaulted("description", &C::description, {}),
                         read_optional("icon", &C::icon, ASSET_PATH),
                         read_defaulted("includeBack", &C::includeBack, false));
    UniqueStatusEffectConfig effect;
    if (auto read = SPEC.read_into(config, effect, path); !read)
        return std::unexpected(std::move(read.error()));
    return effect;
}

}  // namespace

std::expected<std::shared_ptr<StatusEffectDatabase>, StarException>
StatusEffectDatabase::create(Assets const& assets) {
    auto files = assets.scan_extension("statuseffect");
    if (!files)
        return std::unexpected(std::move(files.error()));
    if (auto queued = assets.queue_jsons(files->get()); !queued)
        return std::unexpected(std::move(queued.error()));
    auto database = std::make_shared<StatusEffectDatabase>(ConstructionKey{});
    database->uniqueEffects_.reserve(files->get().size());
    for (auto const& asset : files->get()) {
        auto const& path = asset.string();
        auto registered = database->register_file_(assets, path);
        if (!registered)
            return std::unexpected(assets.with_asset_context(std::move(registered.error()), path,
                                                             "Loading status effect"));
    }
    return database;
}

std::expected<void, StarException> StatusEffectDatabase::register_file_(Assets const& assets,
                                                                        String const& path) {
    auto config = assets.json(path);
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto effect = parse_unique_effect(*config, path);
    if (!effect)
        return std::unexpected(StatusEffectDatabaseException("Error reading StatusEffect config",
                                                             ExceptionDiagnostic(effect.error())));
    effect->origin = assets.origin(path);
    auto [entry, inserted] = uniqueEffects_.try_emplace(effect->name, std::move(*effect));
    if (!inserted)
        return std::unexpected(
            StatusEffectDatabaseException::
                format("Duplicate stat effect named '{}', config file '{}'", entry->first, path));
    return {};
}

std::optional<std::reference_wrapper<UniqueStatusEffectConfig const>>
StatusEffectDatabase::find_unique_effect(UniqueStatusEffect const& effect) const& {
    return uniqueEffects_.find_ref(effect);
}

std::expected<std::reference_wrapper<UniqueStatusEffectConfig const>, StarException>
StatusEffectDatabase::unique_effect_config(UniqueStatusEffect const& effect) const& {
    if (auto definition = find_unique_effect(effect))
        return *definition;
    return std::unexpected(
        StatusEffectDatabaseException::format("No such unique stat effect '{}'", effect));
}

JsonObject UniqueStatusEffectConfig::to_json() const {
    return {{"name", name},
            {"blockingStat", json_from_optional(blockingStat)},
            {"effectConfig", effectConfig},
            {"defaultDuration", defaultDuration},
            {"scripts", json_from_string_list(scripts)},
            {"scriptDelta", scriptDelta},
            {"animationConfig", json_from_optional(animationConfig)},
            {"label", label},
            {"description", description},
            {"icon", json_from_optional(icon)}};
}

}  // namespace Star
