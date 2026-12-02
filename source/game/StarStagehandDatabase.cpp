import star.json;
import std;
import star.string;
import star.format;

import star.assets;
import star.root;
import star.stagehand;
import star.stagehand_database;

namespace Star {

std::expected<std::shared_ptr<StagehandDatabase>, StarException>
StagehandDatabase::create(Root& root) {
    auto database = std::make_shared<StagehandDatabase>(ConstructionKey{}, root);
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto files = (*assets)->scan_extension("stagehand");
    if (!files)
        return std::unexpected(std::move(files.error()));
    if (auto queued = (*assets)->queue_jsons(files->get()); !queued)
        return std::unexpected(std::move(queued.error()));
    database->m_stagehand_types.reserve(files->get().size());
    for (auto const& scanned_file : files->get()) {
        auto const& file = scanned_file.string();
        auto registered = (*assets)->json(file).and_then(
            [&database](Json&& config) { return database->register_type(std::move(config)); });
        if (!registered)
            return std::unexpected(
                StagehandDatabaseException(Star::format("Error loading stagehand type '{}'", file),
                                           (*assets)
                                               ->with_asset_context(std::move(registered.error()),
                                                                    file,
                                                                    "Loading stagehand type")));
    }
    return database;
}

std::expected<void, StarException> StagehandDatabase::register_type(Json&& config) {
    auto type = config.get_string("type");
    if (!type)
        return std::unexpected(std::move(type.error()));
    auto [entry, inserted] = m_stagehand_types.try_emplace(std::move(*type), std::move(config));
    if (!inserted)
        return std::unexpected(
            StagehandDatabaseException::format("Repeat stagehand type name '{}'", entry->first));
    return {};
}

std::expected<std::shared_ptr<Stagehand>, StarException>
StagehandDatabase::create_stagehand(String const& stagehand_type, Json const& overrides) const {
    auto config = m_stagehand_types.get(stagehand_type);
    if (!config)
        return std::unexpected(
            std::move(config.error())
                .with_context(Star::format("Looking up stagehand type '{}'", stagehand_type)));
    auto stagehand = Stagehand::create(m_root, json_merge(config->get(), overrides));
    if (!stagehand)
        return std::unexpected(
            std::move(stagehand.error())
                .with_context(
                    Star::format("Creating stagehand of requested type '{}'", stagehand_type)));
    return stagehand;
}

}  // namespace Star
