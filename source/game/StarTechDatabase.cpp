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
    auto type_name = config.get_string("type");
    if (!type_name)
        return std::unexpected(std::move(type_name.error()));
    auto type = maybe_enum_value<tech_type_names>(*type_name);
    if (!type)
        return std::unexpected(std::move(type.error()));
    if (!*type)
        return std::unexpected(TechDatabaseException::format("Unknown tech type '{}'", *type_name));
    tech.type = **type;
    auto scripts =
        config.get("scripts").and_then([](Json const& value) { return value.array_ptr(); });
    if (!scripts)
        return std::unexpected(std::move(scripts.error()));
    tech.scripts.reserve((*scripts)->size());
    for (auto const& script : **scripts) {
        auto script_name = script.string_ptr();
        if (!script_name)
            return std::unexpected(std::move(script_name.error()));
        tech.scripts.push_back(AssetPath::relative_to(path, **script_name));
    }
    auto animator = config.opt_string("animator");
    if (!animator)
        return std::unexpected(std::move(animator.error()));
    if (*animator)
        tech.animation_config = AssetPath::relative_to(path, **animator);
    auto description = config.get_string("description");
    if (!description)
        return std::unexpected(std::move(description.error()));
    tech.description = std::move(*description);
    // Still validate legacy catalog fields; Lua reads them from parameters.
    auto short_description = config.get("shortDescription").and_then([](Json const& value) {
        return value.string_ptr();
    });
    if (!short_description)
        return std::unexpected(std::move(short_description.error()));
    auto rarity_name = config.get_string("rarity");
    if (!rarity_name)
        return std::unexpected(std::move(rarity_name.error()));
    auto rarity = maybe_enum_value<rarity_names>(*rarity_name);
    if (!rarity)
        return std::unexpected(std::move(rarity.error()));
    if (!*rarity)
        return std::unexpected(
            TechDatabaseException::format("Unknown tech rarity '{}'", *rarity_name));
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
    result->m_tech.reserve(files->get().size());
    for (auto const& asset_file : files->get()) {
        auto const& file = asset_file.string();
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
        if (!result->m_tech.try_emplace(std::move(key), std::move(*tech)).second)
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
    return m_tech.find_ref(name);
}

std::expected<std::reference_wrapper<TechConfig const>, StarException>
TechDatabase::require_tech(String const& name) const& {
    if (auto config = find_tech(name))
        return *config;
    return std::unexpected(TechDatabaseException::format("No such tech '{}'", name));
}

}  // namespace Star
