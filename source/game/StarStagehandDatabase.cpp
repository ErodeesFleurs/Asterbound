import star.json;
import std;
import star.string;
import star.format;

import star.assets;
import star.resource_graph;
import star.stagehand;
import star.stagehand_database;

namespace Star {
class Root;

std::expected<std::shared_ptr<StagehandDatabase>, StarException>
StagehandDatabase::create(ResourceInputs<StagehandDatabase> const& inputs, Root& root) {
    auto database = std::make_shared<StagehandDatabase>(ConstructionKey{}, root);
    auto const& assets = inputs.get<Assets>();
    auto files = assets.scan_extension("stagehand");
    if (!files)
        return std::unexpected(std::move(files.error()));
    if (auto queued = assets.queue_jsons(files->get()); !queued)
        return std::unexpected(std::move(queued.error()));
    database->stagehandTypes_.reserve(files->get().size());
    for (auto const& scannedFile : files->get()) {
        auto const& file = scannedFile.string();
        auto registered = assets.json(file).and_then([&](Json&& config) {
            return database->register_type_({std::move(config), assets.origin(file)});
        });
        if (!registered)
            return std::unexpected(
                StagehandDatabaseException(Star::format("Error loading stagehand type '{}'", file),
                                           assets.with_asset_context(std::move(registered.error()),
                                                                     file,
                                                                     "Loading stagehand type")));
    }
    return database;
}

std::expected<void, StarException> StagehandDatabase::register_type_(Definition definition) {
    auto type = definition.config.get<String>("type");
    if (!type)
        return std::unexpected(std::move(type.error()));
    auto [entry, inserted] = stagehandTypes_.try_emplace(std::move(*type), std::move(definition));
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
    auto stagehand = Stagehand::create(root_, json_merge(config->get().config, overrides));
    if (!stagehand)
        return std::unexpected(
            std::move(stagehand.error())
                .with_context(
                    Star::format("Creating stagehand of requested type '{}'", stagehandType)));
    (*stagehand)->origin_ = config->get().origin;
    return stagehand;
}

}  // namespace Star
