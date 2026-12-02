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

std::expected<TechConfig, StarException> parse_tech(Json const& config, String const& path) {
    TechConfig tech;
    auto name = config.get_string("name");
    if (!name)
        return std::unexpected(std::move(name.error()));
    tech.name = std::move(*name);
    tech.parameters = config;
    auto typeName = config.get_string("type");
    if (!typeName)
        return std::unexpected(std::move(typeName.error()));
    auto type = maybe_enum_value<TECH_TYPE_NAMES>(*typeName);
    if (!type)
        return std::unexpected(std::move(type.error()));
    if (!*type)
        return std::unexpected(TechDatabaseException::format("Unknown tech type '{}'", *typeName));
    tech.type = **type;
    auto scripts =
        config.get("scripts").and_then([](Json const& value) { return value.array_ptr(); });
    if (!scripts)
        return std::unexpected(std::move(scripts.error()));
    tech.scripts.reserve((*scripts)->size());
    for (auto const& script : **scripts) {
        auto scriptName = script.string_ptr();
        if (!scriptName)
            return std::unexpected(std::move(scriptName.error()));
        tech.scripts.push_back(AssetPath::relative_to(path, **scriptName));
    }
    auto animator = config.opt_string("animator");
    if (!animator)
        return std::unexpected(std::move(animator.error()));
    if (*animator)
        tech.animationConfig = AssetPath::relative_to(path, **animator);
    auto description = config.get_string("description");
    if (!description)
        return std::unexpected(std::move(description.error()));
    tech.description = std::move(*description);
    // Still validate legacy catalog fields; Lua reads them from parameters.
    auto shortDescription = config.get("shortDescription").and_then([](Json const& value) {
        return value.string_ptr();
    });
    if (!shortDescription)
        return std::unexpected(std::move(shortDescription.error()));
    auto rarityName = config.get_string("rarity");
    if (!rarityName)
        return std::unexpected(std::move(rarityName.error()));
    auto rarity = maybe_enum_value<RARITY_NAMES>(*rarityName);
    if (!rarity)
        return std::unexpected(std::move(rarity.error()));
    if (!*rarity)
        return std::unexpected(
            TechDatabaseException::format("Unknown tech rarity '{}'", *rarityName));
    auto icon = config.get_string("icon");
    if (!icon)
        return std::unexpected(std::move(icon.error()));
    tech.icon = AssetPath::relative_to(path, *icon);
    return tech;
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
        auto key = tech->name;
        if (!result->tech_.try_emplace(std::move(key), std::move(*tech)).second)
            return std::unexpected(
                assets.with_asset_context(TechDatabaseException::
                                              format("Duplicate tech named '{}', config file '{}'",
                                                     tech->name, file),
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
