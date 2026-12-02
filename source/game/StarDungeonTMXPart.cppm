module;
import std;
import star.string;
import star.list;
import star.format;
import star.json;
import star.rect;
import star.image;
import star.data_stream;
import star.bi_map;
import star.vector;
import star.game_types;
import star.material_types;
import star.random;
import star.set;
import star.thread;
import star.ordered_map;
import star.lru_cache;


import star.item_descriptor;
import star.world_geometry;
import star.dungeon_generator;

namespace Star {
class Root;
}

export module star.dungeon_tmx_part;
import star.tileset_database;

export namespace Star {

namespace Dungeon {
  class TmxMap;

  class TmxTilesets {
  public:
    [[nodiscard]] static std::expected<std::shared_ptr<TmxTilesets>, StarException> create(Root& root, Json const& tmx);

    [[nodiscard]] std::expected<std::reference_wrapper<Tiled::Tile const>, StarException> get_tile(unsigned gid, TileLayer layer) const;

    Tiled::Tile const& null_tile() const {
      return *null_tile_;
    }

  private:
    TmxTilesets() = default;

    // The default empty background tile has clear=true.  (If you use the pink
    // tile in the background, clear will be false instead.) Analogous to
    // empty_material_id.
    std::shared_ptr<Tiled::Tile const> empty_back_tile_;
    // The default foreground tile doesn't have a 'clear' property.  Also
    // returned by tile layers when given coordinates outside the bounds of the
    // layer.  Analogous to the null_material_id that mission maps are initially
    // filled with.
    std::shared_ptr<Tiled::Tile const> null_tile_;

    List<std::shared_ptr<Tiled::Tileset const>> tilesets_;
    List<std::optional<std::reference_wrapper<Tiled::Tile const>>> foreground_tiles_by_gid_;
    List<std::optional<std::reference_wrapper<Tiled::Tile const>>> background_tiles_by_gid_;
  };

  class TmxTileLayer {
  public:
    [[nodiscard]] static std::expected<std::shared_ptr<TmxTileLayer>, StarException> create(Json const& tmx);

    [[nodiscard]] std::expected<std::reference_wrapper<Tiled::Tile const>, StarException> get_tile(std::shared_ptr<TmxTilesets> const& tilesets, Vec2I pos) const;

    unsigned width() const {
      return rect_.x_max() - rect_.x_min() + 1;
    }
    unsigned height() const {
      return rect_.y_max() - rect_.y_min() + 1;
    }

    RectI const& rect() const {
      return rect_;
    }
    String const& name() const {
      return name_;
    }

    TileLayer layer() const {
      return layer_;
    }

    [[nodiscard]] std::expected<bool, StarException> for_each_tile(TmxMap const& map, TileCallback const& callback) const;
    [[nodiscard]] std::expected<bool, StarException> for_each_tile_at(Vec2I pos, TmxMap const& map, TileCallback const& callback) const;

  private:
    TmxTileLayer() = default;
    RectI rect_;
    String name_;
    TileLayer layer_;
    List<unsigned> tile_data_;
  };

  enum class ObjectKind {
    Tile,
    Rectangle,
    Ellipse,
    Polygon,
    Polyline,
    Stagehand
  };

  enum TileFlip {
    Horizontal = 0x80000000u,
    Vertical = 0x40000000u,
    Diagonal = 0x20000000u,
    AllBits = 0xe0000000u
  };

  class TmxObject {
  public:
    [[nodiscard]] static std::expected<std::shared_ptr<TmxObject>, StarException> create(Root& root, std::optional<Json> const& group_properties, Json const& tmx, std::shared_ptr<TmxTilesets> tilesets);

    Vec2I const& pos() const {
      return rect_.min();
    }
    RectI const& rect() const {
      return rect_;
    }
    Tiled::Tile const& tile() const {
      return *tile_;
    }
    ObjectKind kind() const {
      return kind_;
    }

    [[nodiscard]] std::expected<bool, StarException> for_each_tile(TmxMap const& map, TileCallback const& callback) const;
    [[nodiscard]] std::expected<bool, StarException> for_each_tile_at(Vec2I pos, TmxMap const& map, TileCallback const& callback) const;

  private:
    TmxObject() = default;
    [[nodiscard]] std::expected<bool, StarException> visit_tiles(TmxMap const& map, std::optional<Vec2I> query, TileCallback const& callback) const;
    // "Tile Objects" in Tiled are objects that contain an image from a tileset,
    // and have a bunch of their own Tile Object-specific properties.
    struct TileObjectInfo {
      Tiled::Properties tile_properties;
      unsigned flip_bits;
    };

    [[nodiscard]] static std::expected<Vec2I, StarException> read_size(Json const& tmx);
    [[nodiscard]] static std::expected<Vec2I, StarException> read_image_position(Tiled::Properties const& properties);
    [[nodiscard]] static std::expected<ObjectKind, StarException> get_object_kind(Json const& tmx, std::optional<Json> const& object_properties);
    [[nodiscard]] static std::expected<std::optional<TileObjectInfo>, StarException> get_tile_object_info(Json const& tmx, std::shared_ptr<TmxTilesets> tilesets, TileLayer layer);
    [[nodiscard]] static std::expected<TileLayer, StarException> get_layer(std::optional<Json> const& group_properties, std::optional<Json> const& object_properties);

    [[nodiscard]] static std::expected<Vec2I, StarException> read_position(Json const& tmx);
    static StarException tmx_object_error(Vec2I position, String const& msg);

    RectI rect_;
    std::shared_ptr<Tiled::Tile const> tile_;
    TileLayer layer_;
    ObjectKind kind_;
    unsigned object_id_;
    List<Vec2I> polyline_;
  };

  class TmxObjectGroup {
  public:
    [[nodiscard]] static std::expected<std::shared_ptr<TmxObjectGroup>, StarException> create(Root& root, Json const& tmx, std::shared_ptr<TmxTilesets> tilesets);

    List<std::shared_ptr<TmxObject>> const& objects() const {
      return objects_;
    }

    String name() const;

    [[nodiscard]] std::expected<bool, StarException> for_each_tile(TmxMap const& map, TileCallback const& callback) const;
    [[nodiscard]] std::expected<bool, StarException> for_each_tile_at(Vec2I pos, TmxMap const& map, TileCallback const& callback) const;

  private:
    TmxObjectGroup() = default;
    String name_;
    List<std::shared_ptr<TmxObject>> objects_;
  };

  class TmxMap {
  // Factories report malformed maps and unavailable tilesets without publishing
  // a partially initialized map.
  public:
    [[nodiscard]] static std::expected<std::shared_ptr<TmxMap>, StarException> create(Root& root, Json const& tmx);

    List<std::shared_ptr<TmxTileLayer>> const& tile_layers() const {
      return tile_layers_;
    }
    List<std::shared_ptr<TmxObjectGroup>> const& object_groups() const {
      return object_groups_;
    }
    std::shared_ptr<TmxTilesets> const& tilesets() const {
      return tilesets_;
    }
    unsigned width() const {
      return width_;
    }
    unsigned height() const {
      return height_;
    }

    [[nodiscard]] std::expected<bool, StarException> for_each_tile(TileCallback const& callback) const;
    [[nodiscard]] std::expected<bool, StarException> for_each_tile_at(Vec2I pos, TileCallback const& callback) const;

  private:
    TmxMap() = default;
    List<std::shared_ptr<TmxTileLayer>> tile_layers_;
    List<std::shared_ptr<TmxObjectGroup>> object_groups_;

    std::shared_ptr<TmxTilesets> tilesets_;
    unsigned width_, height_;
  };

  class TmxPartReader : public PartReader {
    Root& root_;
  public:
    explicit TmxPartReader(Root& root) : root_(root) {}
    [[nodiscard]] std::expected<void, StarException> read_asset(String const& asset) override;

    Vec2U size() const override;

    [[nodiscard]] std::expected<void, StarException> for_each_tile(TileCallback const& callback) const override;
    [[nodiscard]] std::expected<void, StarException> for_each_tile_at(Vec2I pos,
                                                                      TileCallback const& callback) const override;

  private:

    List<std::pair<String, std::shared_ptr<TmxMap const>>> maps_;
  };
}

}

