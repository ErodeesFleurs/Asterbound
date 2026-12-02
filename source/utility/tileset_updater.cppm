module;
import std;
import star.format;
import star.json;
import star.string;
import star.list;
import star.map;
import star.set;
import star.image;

import star.tileset_database;

namespace Star {

class Logger;

struct Tile {
    String source, database, tileset, name;
    std::shared_ptr<Image const> image;
    Json properties;
};

class TileDatabase {
public:
    TileDatabase(String const& name);

    void define_tile(std::shared_ptr<Tile> const& tile);
    std::shared_ptr<Tile> get_tile(String const& tileName) const;
    String name() const;
    StringSet tile_names() const;
private:
    Map<String, std::shared_ptr<Tile>> tiles_;
    String name_;
};

class Tileset {
public:
    Tileset(Logger& logger, String const& source, String const& name,
            std::shared_ptr<TileDatabase> const& database);

    void define_tile(std::shared_ptr<Tile> const& tile);
    [[nodiscard]] std::expected<void, StarException> export_tileset() const;

    String name() const;
    std::shared_ptr<TileDatabase> database() const;
private:
    String image_dir_name_(String const& baseExportDir) const;
    String relative_path_base_() const;
    Json image_file_reference_(String const& fileName) const;
    Json tile_image_reference_(String const& tileName, String const& database) const;

    // Exports an image for each tile into its own file. Tiles can represent
    // objects with all different sizes, so we use Tiled's "collection of images"
    // tileset feature, which puts each image in its own file.
    [[nodiscard]] std::expected<void, StarException>
    export_tileset_images_(String const& exportDir) const;

    // Read the tileset from the given path, or create a new tileset root
    // structure if it doesn't already exist.
    [[nodiscard]] std::expected<Json, StarException>
    get_tileset_json_(String const& tilesetPath) const;

    // Determine which tiles already exist in the tileset, returning a map
    // which contains the id of each named tile, and the next available Id after
    // the highest Id seen in the tileset.
    [[nodiscard]] std::expected<std::pair<StringMap<std::size_t>, std::size_t>, StarException>
    index_existing_tiles_(Json tileset) const;

    // Update existing and insert new tile definitions in the tileProperties and
    // tileImages objects.
    [[nodiscard]] std::expected<StringSet, StarException>
    update_tiles_(JsonObject& tileProperties, JsonObject& tileImages,
                  StringMap<std::size_t> const& existingTiles, std::size_t& nextId,
                  String const& tilesetPath) const;

    // Mark the given tiles as 'invalid' so they can't be used. (Actually removing
    // them from the tileset would cause the tile indices to change and break
    // existing maps.)
    [[nodiscard]] std::expected<void, StarException>
    invalidate_tiles_(StringSet const& invalidTiles, StringMap<std::size_t> const& existingTiles,
                      JsonObject& tileProperties, JsonObject& tileImages,
                      String const& tilesetPath) const;

    Logger& logger_;
    String source_, name_;
    List<std::shared_ptr<Tile>> tiles_;
    std::shared_ptr<TileDatabase> database_;
};

// The caller owns the logger and keeps it alive through tileset export.
class TilesetUpdater {
public:
    explicit TilesetUpdater(Logger& logger);

    [[nodiscard]] std::expected<void, StarException> define_asset_source(String const& source);
    void define_tile(std::shared_ptr<Tile> const& tile);
    [[nodiscard]] std::expected<void, StarException> export_tilesets();
private:
    std::shared_ptr<TileDatabase> const& get_database_(std::shared_ptr<Tile> const& tile);
    std::shared_ptr<Tileset> const& get_tileset_(std::shared_ptr<Tile> const& tile);

    Logger& logger_;

    // Asset Source -> Tileset Name -> Tileset
    StringMap<StringMap<std::shared_ptr<Tileset>>> tilesets_;
    // Asset Source -> Database Name -> Database
    StringMap<StringMap<std::shared_ptr<TileDatabase>>> databases_;

    // Images that existed before running update_tilesets:
    // Asset Source -> Database Name -> Tile Name
    StringMap<StringMap<StringSet>> preexistingImages_;
};

}  // namespace Star

export module star.tileset_updater;

export namespace Star {
using ::Star::Tile;
using ::Star::TileDatabase;
using ::Star::Tileset;
using ::Star::TilesetUpdater;
}  // namespace Star
