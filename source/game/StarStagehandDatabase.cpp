import star.json;
import std;
import star.string;
import star.format;

import star.assets;
import star.root;
import star.stagehand;
import star.stagehand_database;

namespace Star {

std::expected<std::shared_ptr<StagehandDatabase>, StarException> StagehandDatabase::create(Root& root) {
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
    auto load = [&]() -> std::expected<void, StarException> {
      auto config = (*assets)->json(file);
      if (!config)
        return std::unexpected(std::move(config.error()));
      auto type = config->get_string("type");
      if (!type)
        return std::unexpected(std::move(type.error()));
      auto [entry, inserted] = database->m_stagehand_types.try_emplace(std::move(*type), std::move(*config));
      if (!inserted)
        return std::unexpected(StagehandDatabaseException::format("Repeat stagehand type name '{}'", entry->first));
      return {};
    }();
    if (!load)
      return std::unexpected(StagehandDatabaseException(Star::format("Error loading stagehand type '{}'", file), (*assets)->with_asset_context(std::move(load.error()), file, "Loading stagehand type")));
  }
  return database;
}

std::expected<std::shared_ptr<Stagehand>, StarException> StagehandDatabase::create_stagehand(String const& stagehand_type, Json const& overrides) const {
  auto config = m_stagehand_types.get(stagehand_type);
  if (!config)
    return std::unexpected(std::move(config.error()));
  if (overrides.is_null() || (overrides.is_type(Json::Type::Object) && overrides.size() == 0u))
    return Stagehand::create(m_root, config->get());
  return Stagehand::create(m_root, json_merge(config->get(), overrides));
}

}
