import std;
import star.asset_path;
import star.assets;
import star.bi_map;
import star.format;
import star.game_types;
import star.json;
import star.string;
import star.tech_database;

namespace Star {

namespace {

std::expected<std::pair<String, TechConfig>, StarException> parse_tech(Json const& config,
                                                                       String const& path) {
    auto name = config.get<String>("name");
    if (!name)
        return std::unexpected(std::move(name.error()));
    TechConfig tech;
    tech.parameters = config;
    auto typeName = json_detail::string_field(config, "type");
    if (!typeName)
        return std::unexpected(std::move(typeName.error()));
    auto type = maybe_enum_value<TECH_TYPE_NAMES>(typeName->get());
    if (!type)
        return std::unexpected(std::move(type.error()));
    if (!*type)
        return std::unexpected(
            TechDatabaseException::format("Unknown tech type '{}'", typeName->get()));
    tech.type = **type;
    auto scripts = json_detail::require_field(config, "scripts").and_then([](auto field) {
        return field.get().array_ref();
    });
    if (!scripts)
        return std::unexpected(std::move(scripts.error()));
    tech.scripts.reserve(scripts->get().size());
    for (auto const& script : scripts->get()) {
        auto scriptName = script.string_ref();
        if (!scriptName)
            return std::unexpected(std::move(scriptName.error()));
        tech.scripts.push_back(AssetPath::relative_to(path, scriptName->get()));
    }
    auto animator = config.opt("animator");
    if (!animator)
        return std::unexpected(std::move(animator.error()));
    if (*animator) {
        auto animationPath = (*animator)->string_ref();
        if (!animationPath)
            return std::unexpected(std::move(animationPath.error()));
        tech.animationConfig = AssetPath::relative_to(path, animationPath->get());
    }
    auto description = json_detail::require_field(config, "description").and_then([](auto field) {
        return field.get().string_ptr();
    });
    if (!description)
        return std::unexpected(std::move(description.error()));
    tech.description = std::move(*description);
    // Still validate legacy catalog fields; Lua reads them from parameters.
    if (auto shortDescription = json_detail::string_field(config, "shortDescription");
        !shortDescription)
        return std::unexpected(std::move(shortDescription.error()));
    auto rarityName = json_detail::string_field(config, "rarity");
    if (!rarityName)
        return std::unexpected(std::move(rarityName.error()));
    auto rarity = maybe_enum_value<RARITY_NAMES>(rarityName->get());
    if (!rarity)
        return std::unexpected(std::move(rarity.error()));
    if (!*rarity)
        return std::unexpected(
            TechDatabaseException::format("Unknown tech rarity '{}'", rarityName->get()));
    auto icon = json_detail::string_field(config, "icon");
    if (!icon)
        return std::unexpected(std::move(icon.error()));
    tech.icon = AssetPath::relative_to(path, icon->get());
    return std::pair{std::move(*name), std::move(tech)};
}

}  // namespace

std::expected<std::shared_ptr<TechDatabase>, StarException>
TechDatabase::create(Assets const& assets) {
    auto files = assets.scan_extension("tech");
    if (!files)
        return std::unexpected(std::move(files.error()));
    if (auto queued = assets.queue_jsons(files->get()); !queued)
        return std::unexpected(std::move(queued.error()));
    auto result = std::make_shared<TechDatabase>(ConstructionKey{});
    result->tech_.reserve(files->get().size());
    for (auto const& assetFile : files->get()) {
        auto const& file = assetFile.string();
        auto config = assets.json(file);
        if (!config)
            return std::unexpected(
                assets.with_asset_context(std::move(config.error()), file, "Loading tech"));
        auto tech = parse_tech(*config, file);
        if (!tech)
            return std::unexpected(
                assets.with_asset_context(TechDatabaseException(Star::format("Error reading tech "
                                                                             "config {}",
                                                                             file),
                                                                tech.error()),
                                          file, "Loading tech"));
        auto& [name, configValue] = *tech;
        auto [entry, inserted] = result->tech_.try_emplace(std::move(name), std::move(configValue));
        if (!inserted)
            return std::unexpected(
                assets.with_asset_context(TechDatabaseException::
                                              format("Duplicate tech named '{}', config file '{}'",
                                                     entry->first, file),
                                          file, "Loading tech"));
    }
    return result;
}

std::optional<std::reference_wrapper<TechConfig const>>
TechDatabase::find_tech(String const& name) const& {
    return tech_.find_ref(name);
}

std::expected<std::reference_wrapper<TechConfig const>, StarException>
TechDatabase::require_tech(String const& name) const& {
    if (auto config = find_tech(name))
        return *config;
    return std::unexpected(TechDatabaseException::format("No such tech '{}'", name));
}

}  // namespace Star
