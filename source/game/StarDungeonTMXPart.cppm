module;
import std;
import star.format;
import star.string;
import star.list;
import star.json;
import star.rect;
import star.vector;
import star.game_types;
import star.material_types;
import star.dungeon_generator;

namespace Star {
class Root;
}

export module star.dungeon_tmx_part;
import star.tileset_database;

export namespace Star { namespace dungeon {
class TmxMap;

class TmxTilesets {
    using Sources = std::vector<std::pair<std::uint32_t, std::shared_ptr<tiled::Tileset const>>>;
public:
    // Owned by one content generation. Only immutable GID indexes are shared;
    // individual maps retain their own references even after eviction.
    class Cache {
        friend class TmxMap;
        struct Entry {
            std::shared_ptr<TmxTilesets const> layout;
            std::uint64_t use;
        };
        static constexpr std::size_t CAPACITY = 64;
        std::mutex mutex_;
        std::map<Sources, Entry> layouts_;
        std::uint64_t clock_{};

        std::shared_ptr<TmxTilesets const> find_(Sources const& sources);
        std::shared_ptr<TmxTilesets const> publish_(Sources sources,
                                                   std::shared_ptr<TmxTilesets const> layout);
    };
    [[nodiscard]] static std::expected<TmxTilesets, StarException> create(Root& root,
                                                                          Json const& tmx);

    [[nodiscard]] std::expected<std::reference_wrapper<tiled::Tile const>, StarException>
    get_tile(std::uint32_t gid, TileLayer layer) const;

    tiled::Tile const& null_tile() const {
        return *nullTile_;
    }
private:
    TmxTilesets() = default;
    friend class TmxMap;
    [[nodiscard]] static std::expected<Sources, StarException>
    resolve_(Root& root, Json const& tmx);
    [[nodiscard]] static std::expected<TmxTilesets, StarException>
    index_(Root& root, Sources const& sources);

    // The default empty background tile has clear=true.  (If you use the pink
    // tile in the background, clear will be false instead.) Analogous to
    // empty_material_id.
    std::shared_ptr<tiled::Tile const> emptyBackTile_;
    // The default foreground tile doesn't have a 'clear' property.  Also
    // returned by tile layers when given coordinates outside the bounds of the
    // layer.  Analogous to the null_material_id that mission maps are initially
    // filled with.
    std::shared_ptr<tiled::Tile const> nullTile_;

    List<std::shared_ptr<tiled::Tileset const>> tilesets_;
    struct GidRange {
        std::uint32_t firstGid, lastGid, tilesetFirstGid;
        std::size_t tilesetIndex;
    };
    struct GidTiles {
        std::reference_wrapper<tiled::Tile const> foreground, background;
    };
    List<GidTiles> denseTiles_;
    List<GidRange> sparseRanges_;
    std::optional<std::uint32_t> lastGid_;
};

class TmxTileLayer {
public:
    [[nodiscard]] static std::expected<TmxTileLayer, StarException> create(Json const& tmx);

    [[nodiscard]] std::expected<std::reference_wrapper<tiled::Tile const>, StarException>
    get_tile(TmxTilesets const& tilesets, Vec2I pos) const;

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

    [[nodiscard]] std::expected<bool, StarException>
    for_each_tile(TmxMap const& map, TileCallback const& callback) const;
    [[nodiscard]] std::expected<bool, StarException>
    for_each_tile_at(Vec2I pos, TmxMap const& map, TileCallback const& callback) const;
private:
    TmxTileLayer() = default;
    [[nodiscard]] std::optional<std::size_t> tile_index_(int x, std::int64_t y) const;
    std::uint32_t gid_at_(std::size_t index) const;
    RectI rect_;
    String name_;
    TileLayer layer_;
    std::variant<std::vector<std::uint8_t>, std::vector<std::uint16_t>,
                 std::vector<std::uint32_t>> tileData_;
};

enum class ObjectKind { Tile, Rectangle, Ellipse, Polygon, Polyline, Stagehand };

enum TileFlip {
    Horizontal = 0x80000000u,
    Vertical = 0x40000000u,
    Diagonal = 0x20000000u,
    AllBits = 0xe0000000u
};

class TmxObject {
public:
    [[nodiscard]] static std::expected<TmxObject, StarException>
    create(Root& root, std::optional<Json> const& groupProperties, Json const& tmx,
           TmxTilesets const& tilesets);

    Vec2I const& pos() const {
        return rect_.min();
    }
    RectI const& rect() const {
        return rect_;
    }
    tiled::Tile const& tile() const {
        return *tile_;
    }
    ObjectKind kind() const {
        return kind_;
    }

    [[nodiscard]] std::expected<bool, StarException>
    for_each_tile(TmxMap const& map, TileCallback const& callback) const;
    [[nodiscard]] std::expected<bool, StarException>
    for_each_tile_at(Vec2I pos, TmxMap const& map, TileCallback const& callback) const;
private:
    TmxObject() = default;
    [[nodiscard]] std::expected<bool, StarException>
    visit_tiles_(TmxMap const& map, std::optional<Vec2I> query, TileCallback const& callback) const;
    // "Tile Objects" in Tiled are objects that contain an image from a tileset,
    // and have a bunch of their own Tile Object-specific properties.
    struct TileObjectInfo {
        std::reference_wrapper<tiled::Properties const> tileProperties;
        unsigned flipBits;
    };

    [[nodiscard]] static std::expected<Vec2I, StarException> read_size_(Json const& tmx);
    [[nodiscard]] static std::expected<Vec2I, StarException>
    read_image_position_(tiled::Properties const& properties);
    [[nodiscard]] static std::expected<ObjectKind, StarException>
    get_object_kind_(Json const& tmx, std::optional<Json> const& objectProperties);
    [[nodiscard]] static std::expected<std::optional<TileObjectInfo>, StarException>
    get_tile_object_info_(Json const& tmx, TmxTilesets const& tilesets, TileLayer layer);
    [[nodiscard]] static std::expected<TileLayer, StarException>
    get_layer_(std::optional<Json> const& groupProperties,
               std::optional<Json> const& objectProperties);

    [[nodiscard]] static std::expected<Vec2I, StarException> read_position_(Json const& tmx);
    static StarException tmx_object_error_(Vec2I position, String const& msg);

    RectI rect_;
    std::shared_ptr<tiled::Tile const> tile_;
    ObjectKind kind_;
    List<Vec2I> polyline_;
};

class TmxObjectGroup {
public:
    [[nodiscard]] static std::expected<TmxObjectGroup, StarException>
    create(Root& root, Json const& tmx, TmxTilesets const& tilesets);

    List<TmxObject> const& objects() const {
        return objects_;
    }

    String const& name() const {
        return name_;
    }

    [[nodiscard]] std::expected<bool, StarException>
    for_each_tile(TmxMap const& map, TileCallback const& callback) const;
    [[nodiscard]] std::expected<bool, StarException>
    for_each_tile_at(Vec2I pos, TmxMap const& map, TileCallback const& callback) const;
private:
    TmxObjectGroup() = default;
    String name_;
    List<TmxObject> objects_;
};

class TmxMap {
    // Factories report malformed maps and unavailable tilesets without publishing
    // a partially initialized map.
public:
    [[nodiscard]] static std::expected<TmxMap, StarException>
    create(Root& root, Json const& tmx, std::shared_ptr<TmxTilesets::Cache> const& cache = {});

    List<TmxTileLayer> const& tile_layers() const {
        return tileLayers_;
    }
    List<TmxObjectGroup> const& object_groups() const {
        return objectGroups_;
    }
    TmxTilesets const& tilesets() const {
        return *tilesets_;
    }
    unsigned width() const {
        return width_;
    }
    unsigned height() const {
        return height_;
    }

    [[nodiscard]] std::expected<bool, StarException>
    for_each_tile(TileCallback const& callback) const;
    [[nodiscard]] std::expected<bool, StarException>
    for_each_tile_at(Vec2I pos, TileCallback const& callback) const;
private:
    TmxMap(std::shared_ptr<TmxTilesets const> tilesets, unsigned width, unsigned height)
        : tilesets_(std::move(tilesets)),
          width_(width),
          height_(height) {}
    List<TmxTileLayer> tileLayers_;
    List<TmxObjectGroup> objectGroups_;

    std::shared_ptr<TmxTilesets const> tilesets_;
    unsigned width_, height_;
};

class TmxPartReader : public PartReader {
public:
    explicit TmxPartReader(Root& root, std::weak_ptr<TmxTilesets::Cache> cache = {})
        : root_(root), cache_(std::move(cache)) {}
    [[nodiscard]] std::expected<void, StarException> read_asset(String const& asset) override;

    Vec2U size() const override;

    [[nodiscard]] std::expected<void, StarException>
    for_each_tile(TileCallback const& callback) const override;
    [[nodiscard]] std::expected<void, StarException>
    for_each_tile_at(Vec2I pos, TileCallback const& callback) const override;
private:
    Root& root_;
    std::weak_ptr<TmxTilesets::Cache> cache_;
    List<TmxMap> maps_;
};
}}  // namespace Star::dungeon
