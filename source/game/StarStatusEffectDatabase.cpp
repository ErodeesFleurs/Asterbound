import std;
import star.asset_path;
import star.assets;
import star.format;
import star.json;
import star.json_extra;
import star.map;
import star.status_effect_database;
import star.status_types;
import star.string;

namespace Star {

namespace {

std::expected<std::optional<String>, StarException>
optional_asset_path(Json const& config, String const& key, String const& source) {
    auto field = config.find(key);
    if (!field)
        return std::unexpected(std::move(field.error()));
    if (!*field || (**field).get().is_null())
        return std::nullopt;
    auto path = (**field).get().string_ref();
    if (!path)
        return std::unexpected(std::move(path.error()));
    return AssetPath::relative_to(source, path->get());
}

std::expected<UniqueStatusEffectConfig, StarException> parse_unique_effect(Json const& config,
                                                                           String const& path) {
    UniqueStatusEffectConfig effect;
    auto name = config.get<String>("name");
    if (!name)
        return std::unexpected(std::move(name.error()));
    effect.name = std::move(*name);
    auto blockingStat = config.opt<String>("blockingStat");
    if (!blockingStat)
        return std::unexpected(std::move(blockingStat.error()));
    effect.blockingStat = std::move(*blockingStat);
    auto settings = config.find("effectConfig");
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    if (*settings) {
        effect.effectConfig = (**settings).get();
    } else {
        static Json const emptyConfig = JsonObject{};
        effect.effectConfig = emptyConfig;
    }
    auto duration = config.get<float>("defaultDuration", 0.0f);
    if (!duration)
        return std::unexpected(std::move(duration.error()));
    effect.defaultDuration = *duration;
    auto scripts = config.find("scripts");
    if (!scripts)
        return std::unexpected(std::move(scripts.error()));
    if (*scripts) {
        auto entries = (**scripts).get().array_ref();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        effect.scripts.reserve(entries->get().size());
        for (auto const& entry : entries->get()) {
            auto script = entry.string_ref();
            if (!script)
                return std::unexpected(std::move(script.error()));
            effect.scripts.push_back(AssetPath::relative_to(path, script->get()));
        }
    }
    auto delta = config.get<std::uint64_t>("scriptDelta", 1);
    if (!delta)
        return std::unexpected(std::move(delta.error()));
    if (!std::in_range<unsigned>(*delta))
        return std::unexpected(JsonException::format("scriptDelta must be between 0 and {}",
                                                     std::numeric_limits<unsigned>::max()));
    effect.scriptDelta = static_cast<unsigned>(*delta);
    auto animation = optional_asset_path(config, "animationConfig", path);
    if (!animation)
        return std::unexpected(std::move(animation.error()));
    effect.animationConfig = std::move(*animation);
    auto label = config.get<String>("label", "");
    if (!label)
        return std::unexpected(std::move(label.error()));
    effect.label = std::move(*label);
    auto description = config.get<String>("description", "");
    if (!description)
        return std::unexpected(std::move(description.error()));
    effect.description = std::move(*description);
    auto icon = optional_asset_path(config, "icon", path);
    if (!icon)
        return std::unexpected(std::move(icon.error()));
    effect.icon = std::move(*icon);
    auto includeBack = config.get<bool>("includeBack", false);
    if (!includeBack)
        return std::unexpected(std::move(includeBack.error()));
    effect.includeBack = *includeBack;
    return effect;
}

}  // namespace

std::expected<std::shared_ptr<StatusEffectDatabase>, StarException>
StatusEffectDatabase::create(Assets const& assets) {
    auto files = assets.scan_extension("statuseffect");
    if (!files)
        return std::unexpected(std::move(files.error()));
    auto queued = assets.queue_jsons(files->get());
    if (!queued)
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
