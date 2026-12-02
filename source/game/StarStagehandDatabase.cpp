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
    database->stagehandTypes_.reserve(files->get().size());
    for (auto const& scannedFile : files->get()) {
        auto const& file = scannedFile.string();
        auto registered = (*assets)->json(file).and_then(
            [&database](Json&& config) { return database->register_type_(std::move(config)); });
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

std::expected<void, StarException> StagehandDatabase::register_type_(Json&& config) {
    auto type = config.get_string("type");
    if (!type)
        return std::unexpected(std::move(type.error()));
    auto [entry, inserted] = stagehandTypes_.try_emplace(std::move(*type), std::move(config));
    if (!inserted)
        return std::unexpected(
            StagehandDatabaseException::format("Repeat stagehand type name '{}'", entry->first));
    return {};
}

std::expected<std::shared_ptr<Stagehand>, StarException>
StagehandDatabase::create_stagehand(String const& stagehandType, Json const& overrides) const {
    auto config = stagehandTypes_.get(stagehandType);
    if (!config)
        return std::unexpected(
            std::move(config.error())
                .with_context(Star::format("Looking up stagehand type '{}'", stagehandType)));
    auto stagehand = Stagehand::create(root_, json_merge(config->get(), overrides));
    if (!stagehand)
        return std::unexpected(
            std::move(stagehand.error())
                .with_context(
                    Star::format("Creating stagehand of requested type '{}'", stagehandType)));
    return stagehand;
}

}  // namespace Star
