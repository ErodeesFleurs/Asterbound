#include <cstdio>
import std;
import star.format;
import star.string;
import star.io_device;
import star.file;
import star.logging;
import star.json;
import star.game_types;
import star.lexical_cast;
import star.tileset_updater;
import star.list;
import star.map;
import star.set;
import star.image;
import star.tileset_database;

using namespace Star;

String const INVALID_TILE_IMAGE = "../packed/invalid.png";
String const ASSETS_TILESET_DIRECTORY = "tilesets";
String const TILE_IMAGES_DIRECTORY = "../../../../tiled";
int const INDENTATION = 2;

String unix_file_join(String const& dirname, String const& filename) {
    std::string dir = dirname.utf8(), file = filename.utf8();
    while (!dir.empty() && (dir.back() == '\\' || dir.back() == '/'))
        dir.pop_back();
    auto start = file.find_first_not_of("\\/");
    file = start == std::string::npos ? std::string{} : file.substr(start);
    dir += '/';
    dir += file;
    std::replace(dir.begin(), dir.end(), '\\', '/');
    return String(std::move(dir));
}

TileDatabase::TileDatabase(String const& name) : name_(name) {}

void TileDatabase::define_tile(std::shared_ptr<::Star::Tile> const& tile) {
    tiles_[tile->name] = tile;
}

std::shared_ptr<::Star::Tile> TileDatabase::get_tile(String const& tileName) const {
    return tiles_.maybe(tileName).value_or(nullptr);
}

String TileDatabase::name() const {
    return name_;
}

StringSet TileDatabase::tile_names() const {
    return StringSet::from(tiles_.keys());
}

Tileset::Tileset(Logger& logger, String const& source, String const& name,
                 std::shared_ptr<::Star::TileDatabase> const& database)
    : logger_(logger),
      source_(source),
      name_(name),
      tiles_(),
      database_(database) {}

void Tileset::define_tile(std::shared_ptr<::Star::Tile> const& tile) {
    // Each tileset must be exported from a single database. When a tile switches
    // to another tileset (e.g. because an object has changed category), we allow
    // it to stay in the previous tileset to avoid breaking maps.
    // This means that if we exported a mix of, e.g. materials, liquids and
    // objects (which would cause the assertion failure below) it'd be harder to
    // check if a tile still exists in the database and should be exported
    // despite no longer belonging to the tileset.
    if constexpr (Star::DEBUG_ENABLED) {
        Star::star_assert_failed((source_ == tile->source));
    }
    if constexpr (Star::DEBUG_ENABLED) {
        Star::star_assert_failed((database_->name() == tile->database));
    }

    tiles_.push_back(tile);
}

[[nodiscard]]
std::expected<std::optional<std::pair<String, String>>, StarException>
parse_asset_source(String const& source) {
    auto directory = File::is_directory(source);
    if (!directory)
        return std::unexpected(std::move(directory.error()));
    if (!*directory)
        return std::optional<std::pair<String, String>>{};

    std::string path = source.utf8();
    while (!path.empty() && (path.back() == '/' || path.back() == '\\'))
        path.pop_back();
    String sourcePath(path);
    auto separator = path.find_last_of("/\\");
    String sourceName(separator == std::string::npos ? path : path.substr(separator + 1));

    return std::make_optional(std::make_pair(sourceName, sourcePath));
}

String tileset_export_dir(String const& sourcePath, String const& sourceName) {
    return StringList{sourcePath, ASSETS_TILESET_DIRECTORY, sourceName}.join("/");
}

std::expected<void, StarException> Tileset::export_tileset() const {
    auto parsedSource = parse_asset_source(source_);
    if (!parsedSource)
        return std::unexpected(std::move(parsedSource.error()));
    if (!*parsedSource)
        return {};
    auto const& [sourceName, sourcePath] = **parsedSource;
    String exportDir = tileset_export_dir(sourcePath, sourceName);
    String tilesetPath = unix_file_join(exportDir, name_ + ".json");
    auto directory = File::create_directories(File::dir_name(tilesetPath));
    if (!directory)
        return std::unexpected(std::move(directory.error()));
    auto logged = logger_.info("Updating tileset at {}", tilesetPath);
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    auto loaded = get_tileset_json_(tilesetPath);
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    Json root = std::move(*loaded);
    auto properties = root.get<JsonObject>("tileproperties", JsonObject{});
    if (!properties)
        return std::unexpected(std::move(properties.error()));
    JsonObject tileProperties = std::move(*properties), tileImages;
    auto indexed = index_existing_tiles_(root);
    if (!indexed)
        return std::unexpected(std::move(indexed.error()));
    auto& [existingTiles, nextId] = *indexed;
    auto updated = update_tiles_(tileProperties, tileImages, existingTiles, nextId, tilesetPath);
    if (!updated)
        return std::unexpected(std::move(updated.error()));
    auto invalidTiles = StringSet::from(existingTiles.keys()).difference(*updated);
    auto invalidated =
        invalidate_tiles_(invalidTiles, existingTiles, tileProperties, tileImages, tilesetPath);
    if (!invalidated)
        return std::unexpected(std::move(invalidated.error()));
    for (std::size_t id = 0; id < nextId; ++id) {
        String idKey = Star::to_string(id);
        if (!tileProperties.contains(idKey))
            tileProperties[idKey] = JsonObject{{"invalid", "true"}};
        if (!tileImages.contains(idKey))
            tileImages[idKey] = image_file_reference_(INVALID_TILE_IMAGE);
    }
    auto withImages = root.set("tiles", tileImages);
    if (!withImages)
        return std::unexpected(std::move(withImages.error()));
    auto withProperties = withImages->set("tileproperties", tileProperties);
    if (!withProperties)
        return std::unexpected(std::move(withProperties.error()));
    auto complete = withProperties->set("tilecount", nextId);
    if (!complete)
        return std::unexpected(std::move(complete.error()));
    auto text = complete->print_json(INDENTATION, true);
    if (!text)
        return std::unexpected(std::move(text.error()));
    auto images = export_tileset_images_(exportDir);
    if (!images)
        return std::unexpected(std::move(images.error()));
    return File::overwrite_file_with_rename(*text, tilesetPath);
}

String Tileset::name() const {
    return name_;
}

std::shared_ptr<::Star::TileDatabase> Tileset::database() const {
    return database_;
}

String image_export_dir_name(String const& baseExportDir, String const& assetSourceName) {
    String dir = unix_file_join(baseExportDir, TILE_IMAGES_DIRECTORY);
    return unix_file_join(dir, assetSourceName);
}

String Tileset::image_dir_name_(String const& baseExportDir) const {
    std::string path = source_.utf8();
    while (!path.empty() && (path.back() == '/' || path.back() == '\\'))
        path.pop_back();
    auto separator = path.find_last_of("/\\");
    String sourceName(separator == std::string::npos ? path : path.substr(separator + 1));
    return image_export_dir_name(baseExportDir, sourceName);
}

String Tileset::relative_path_base_() const {
    int subdirs = -1;
    bool inComponent = false;
    for (char c : name_.utf8()) {
        if (c == '/' || c == '\\') {
            inComponent = false;
        } else if (!inComponent) {
            ++subdirs;
            inComponent = true;
        }
    }
    String relativePathBase;
    if (subdirs == 0) {
        relativePathBase = ".";
    } else {
        StringList path;
        for (int i = 0; i < subdirs; ++i)
            path.push_back("..");
        relativePathBase = path.join("/");
    }
    return relativePathBase;
}

Json Tileset::image_file_reference_(String const& fileName) const {
    String tileImagePath = unix_file_join(image_dir_name_(relative_path_base_()), fileName);
    return JsonObject{{"image", tileImagePath}};
}

Json Tileset::tile_image_reference_(String const& tileName, String const& database) const {
    String tileImageName = unix_file_join(database, tileName + ".png");
    return image_file_reference_(tileImageName);
}

std::expected<void, StarException> Tileset::export_tileset_images_(String const& exportDir) const {
    for (auto const& tile : tiles_) {
        String imageDir = unix_file_join(image_dir_name_(exportDir), tile->database);
        auto directory = File::create_directories(imageDir);
        if (!directory)
            return std::unexpected(std::move(directory.error()));
        String imageName = unix_file_join(imageDir, tile->name + ".png");
        auto logged = logger_.info("Updating image {}", imageName);
        if (!logged)
            return std::unexpected(std::move(logged.error()));
        File outputFile(std::move(imageName));
        if (auto opened = outputFile.open(IOMode::Write); !opened)
            return std::unexpected(std::move(opened.error()));
        auto written = tile->image->write_png(logger_, outputFile);
        if (!written)
            return std::unexpected(std::move(written.error()));
        auto closed = outputFile.close();
        if (!closed)
            return std::unexpected(std::move(closed.error()));
    }
    return {};
}

std::expected<Json, StarException> Tileset::get_tileset_json_(String const& tilesetPath) const {
    auto exists = File::exists(tilesetPath);
    if (!exists)
        return std::unexpected(std::move(exists.error()));
    if (*exists) {
        auto text = File::read_file_string(tilesetPath);
        if (!text)
            return std::unexpected(std::move(text.error()));
        return Json::parse_json(*text);
    } else {
        auto logged = logger_.warn("Tileset {} wasn't already present. Creating it from scratch. "
                                   "Any maps already using this tileset may be "
                                   "broken.",
                                   tilesetPath);
        if (!logged)
            return std::unexpected(std::move(logged.error()));
        return JsonObject{{"margin", 0},
                          {"name", name_},
                          {"properties", JsonObject{}},
                          {"spacing", 0},
                          {"tilecount", tiles_.size()},
                          {"tileheight", TILE_PIXELS},
                          {"tilewidth", TILE_PIXELS},
                          {"tiles", JsonObject{}},
                          {"tileproperties", JsonObject{}}};
    }
}

std::expected<std::pair<StringMap<std::size_t>, std::size_t>, StarException>
Tileset::index_existing_tiles_(Json tileset) const {
    StringMap<std::size_t> existingTiles;
    std::size_t nextId = 0;
    auto properties = tileset.get<JsonObject>("tileproperties");
    if (!properties)
        return std::unexpected(std::move(properties.error()));
    for (auto const& entry : *properties) {
        auto id = lexical_cast<std::size_t>(entry.first);
        if (!id)
            return std::unexpected(std::move(id.error()));
        auto containsName = entry.second.contains("//name");
        if (!containsName)
            return std::unexpected(std::move(containsName.error()));
        if (*containsName) {
            auto name = entry.second.get<String>("//name");
            if (!name)
                return std::unexpected(std::move(name.error()));
            existingTiles[*name] = *id;
            nextId = std::max(*id + 1, nextId);
        }
    }
    return std::make_pair(existingTiles, nextId);
}

std::expected<StringSet, StarException>
Tileset::update_tiles_(JsonObject& tileProperties, JsonObject& tileImages,
                       StringMap<std::size_t> const& existingTiles, std::size_t& nextId,
                       String const& tilesetPath) const {
    StringSet updatedTiles;
    for (std::shared_ptr<::Star::Tile> const& tile : tiles_) {
        Json properties = tile->properties;
        std::size_t id = 0;

        if (auto existing = existingTiles.find_ref(tile->name)) {
            id = existing->get();
        } else {
            if (auto written = Star::print("Adding '{}' to {}\n", tile->name, tilesetPath);
                !written)
                return std::unexpected(std::move(written.error()));
            id = nextId++;
        }

        tileProperties[Star::to_string(id)] = std::move(properties);
        tileImages[Star::to_string(id)] = tile_image_reference_(tile->name, tile->database);

        updatedTiles.add(tile->name);
    }
    return updatedTiles;
}

std::expected<void, StarException>
Tileset::invalidate_tiles_(StringSet const& invalidTiles,
                           StringMap<std::size_t> const& existingTiles, JsonObject& tileProperties,
                           JsonObject& tileImages, String const& tilesetPath) const {
    for (String tileName : invalidTiles) {
        auto indexed = existingTiles.get(tileName);
        if (!indexed)
            return std::unexpected(std::move(indexed.error()));
        std::size_t id = indexed->get();

        if (std::shared_ptr<::Star::Tile> const& tile = database_->get_tile(tileName)) {
            // Tile has moved category, but we're leaving it in this tileset to avoid
            // breaking existing maps.
            tileProperties[Star::to_string(id)] = tile->properties;
            tileImages[Star::to_string(id)] = tile_image_reference_(tile->name, tile->database);
        } else {
            auto invalid = tileProperties[Star::to_string(id)].contains("invalid");
            if (!invalid)
                return std::unexpected(std::move(invalid.error()));
            if (!*invalid) {
                if (auto written = Star::print("Removing '{}' from {}\n", tileName, tilesetPath);
                    !written)
                    return std::unexpected(std::move(written.error()));
            }
            tileProperties[Star::to_string(id)] =
                JsonObject{{"//name", tileName}, {"invalid", "true"}};
            tileImages[Star::to_string(id)] = image_file_reference_(INVALID_TILE_IMAGE);
        }
    }
    return {};
}

TilesetUpdater::TilesetUpdater(Logger& logger) : logger_(logger) {}

std::expected<void, StarException> TilesetUpdater::define_asset_source(String const& source) {
    auto parsedSource = parse_asset_source(source);
    if (!parsedSource)
        return std::unexpected(std::move(parsedSource.error()));
    if (!*parsedSource)
        return {};

    String sourceName;
    String sourcePath;
    std::tie(sourceName, sourcePath) = **parsedSource;
    String tilesetDir = tileset_export_dir(sourcePath, sourceName);
    String imageDir = image_export_dir_name(tilesetDir, sourceName);

    auto logged = logger_.info("Scanning {} for images...", imageDir);
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    auto directory = File::is_directory(imageDir);
    if (!directory)
        return std::unexpected(std::move(directory.error()));
    if (!*directory)
        return {};

    auto entries = File::directory_entries(imageDir);
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    for (std::pair<String, bool> const& entry : *entries) {
        // Never follow a symlinked directory: it can point outside of the asset
        // source, or at one of its own parents.
        auto symlink = File::is_symlink(unix_file_join(imageDir, entry.first));
        if (!symlink)
            return std::unexpected(std::move(symlink.error()));
        if (*symlink) {
            auto warning = logger_.warn("TilesetUpdater: Not scanning '{}' because it is a symlink",
                                        entry.first);
            if (!warning)
                return std::unexpected(std::move(warning.error()));
            continue;
        }

        if (entry.second) {
            String databaseName = entry.first;
            String databasePath = unix_file_join(imageDir, databaseName);
            auto loggedDatabase = logger_.info("Scanning database {}...", databaseName);
            if (!loggedDatabase)
                return std::unexpected(std::move(loggedDatabase.error()));
            auto images = File::directory_entries(databasePath);
            if (!images)
                return std::unexpected(std::move(images.error()));
            for (std::pair<String, bool> const& image : *images) {
                if (image.second || !image.first.utf8().ends_with(".png"))
                    return std::unexpected(
                        StarException::format("Unexpected entry in tile image database: {}",
                                              image.first));
                String tileName(image.first.utf8().substr(0, image.first.utf8().size() - 4));
                preexistingImages_[sourceName][databaseName].add(tileName);
            }
        }
    }
    return {};
}

void TilesetUpdater::define_tile(std::shared_ptr<::Star::Tile> const& tile) {
    get_database_(tile)->define_tile(tile);
    get_tileset_(tile)->define_tile(tile);
}

std::expected<void, StarException> TilesetUpdater::export_tilesets() {
    for (auto const& tilesets : tilesets_) {
        auto parsedAssetSource = parse_asset_source(tilesets.first);
        if (!parsedAssetSource)
            return std::unexpected(std::move(parsedAssetSource.error()));
        if (!*parsedAssetSource) {
            auto logged =
                logger_.info("Not updating tilesets in {} because it is packed", tilesets.first);
            if (!logged)
                return std::unexpected(std::move(logged.error()));
            continue;
        }
        String sourceName;
        String sourcePath;
        std::tie(sourceName, sourcePath) = **parsedAssetSource;

        String tilesetDir = tileset_export_dir(sourcePath, sourceName);
        String imageDir = image_export_dir_name(tilesetDir, sourceName);

        for (auto const& tileset : tilesets.second.values()) {
            auto exported = tileset->export_tileset();
            if (!exported)
                return std::unexpected(std::move(exported.error()));
        }

        for (auto const& database : databases_[tilesets.first].values()) {
            String databaseImagePath = unix_file_join(imageDir, database->name());
            StringSet unusedImages =
                preexistingImages_[sourceName][database->name()].difference(database->tile_names());
            for (String tileName : unusedImages) {
                String tileImagePath = unix_file_join(databaseImagePath, tileName + ".png");
                auto file = File::is_regular_file(tileImagePath);
                if (!file)
                    return std::unexpected(std::move(file.error()));
                if (!*file)
                    return std::unexpected(
                        StarException::format("Expected unused tile image file: {}",
                                              tileImagePath));
                if (auto written = Star::print("Removing unused tile image tiled/{}/{}/{}.png\n",
                                               sourceName, database->name(), tileName);
                    !written)
                    return std::unexpected(std::move(written.error()));
                auto removed = File::remove(tileImagePath);
                if (!removed)
                    return std::unexpected(std::move(removed.error()));
            }
            preexistingImages_[sourceName][database->name()] = database->tile_names();
        }
    }
    return {};
}

std::shared_ptr<::Star::TileDatabase> const&
TilesetUpdater::get_database_(std::shared_ptr<::Star::Tile> const& tile) {
    auto& databases = databases_[tile->source];
    if (!databases.contains(tile->database))
        databases[tile->database] = std::make_shared<TileDatabase>(tile->database);
    return databases[tile->database];
}

std::shared_ptr<::Star::Tileset> const&
TilesetUpdater::get_tileset_(std::shared_ptr<::Star::Tile> const& tile) {
    std::shared_ptr<::Star::TileDatabase> database = get_database_(tile);
    auto& tilesets = tilesets_[tile->source];
    if (!tilesets.contains(tile->tileset))
        tilesets[tile->tileset] =
            std::make_shared<Tileset>(logger_, tile->source, tile->tileset, database);
    return tilesets[tile->tileset];
}
