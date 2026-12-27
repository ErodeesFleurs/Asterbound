module;
import std;
import star.resource_graph;
import star.string;
import star.list;
import star.format;
import star.json;
import star.image;
import star.data_stream;
import star.bi_map;
import star.game_types;
import star.random;
import star.thread;
import star.lexical_cast;
import star.ordered_map;
import star.lru_cache;
import star.set;
import star.item_descriptor;
import star.world_geometry;
import star.dungeon_generator;

namespace Star {
class Root;
class Assets;
namespace tiled {
inline constexpr auto LAYER_NAMES =
    sorted_enum_names(std::to_array<std::pair<TileLayer, std::string_view>>({
        {TileLayer::Foreground, "front"},
        {TileLayer::Background, "back"},
    }));

// Tiled stores property values as strings, including encoded JSON values.
class Properties {
public:
    Properties();
    Properties(Json json);
    Json const& json() const& {
        return properties_;
    }
    Json const& json() const&& = delete;
    [[nodiscard]] Properties inherit(Json const& defaults) const;
    [[nodiscard]] Properties inherit(Properties const& defaults) const;
    [[nodiscard]] std::expected<bool, StarException> contains(String const& name) const;
    template <typename T>
    [[nodiscard]] std::expected<T, StarException> get(String const& name) const;
    template <typename T>
    [[nodiscard]] std::expected<std::optional<T>, StarException> opt(String const& name) const;
    template <typename T>
    [[nodiscard]] std::expected<void, StarException> set(String const& name, T const& value);
private:
    Json properties_;
};

class Tile : public dungeon::Tile {
public:
    [[nodiscard]] static std::expected<std::shared_ptr<Tile>, StarException>
    create(Root& root, Properties const& properties, TileLayer layer, bool flipX = false);
    Properties properties;
private:
    friend class Tileset;
    enum class Reuse { None, Whole, Definitions, SkipImplicitClear };
    explicit Tile(Properties properties) : properties(std::move(properties)) {}
    [[nodiscard]] std::expected<Reuse, StarException> init_(Root& root, TileLayer layer, bool flipX);
};

class Tileset {
public:
    [[nodiscard]] static std::expected<std::shared_ptr<Tileset>, StarException>
    create(Root& root, Json const& json);
    [[nodiscard]] std::expected<std::shared_ptr<Tile const>, StarException>
    get_tile(std::size_t id, TileLayer layer) const;
    std::size_t size() const;
    // Borrow while the tileset is alive. Empty entries are intentional TMX holes.
    List<std::shared_ptr<Tile const>> const& tiles(TileLayer layer) const;
private:
    Tileset() = default;
    List<std::shared_ptr<Tile const>> tilesBack_, tilesFront_;
};
}  // namespace tiled

class TilesetDatabase {
public:
    [[nodiscard]] static std::expected<std::shared_ptr<TilesetDatabase>, StarException>
    create(ResourceInputs<TilesetDatabase> const& inputs, Root& root);
    [[nodiscard]] std::expected<std::shared_ptr<tiled::Tileset const>, StarException>
    get(String const& path) const;
private:
    TilesetDatabase(Root& root, std::shared_ptr<Assets const> assets)
        : root_(root),
          assets_(std::move(assets)) {}
    [[nodiscard]] std::expected<std::shared_ptr<tiled::Tileset const>, StarException>
    read_tileset_(String const& path) const;
    Root& root_;
    std::shared_ptr<Assets const> assets_;
    struct Load {
        explicit Load(String const& path) : path(path) {}
        String path;
        std::condition_variable completed;
        bool finished = false;
        std::shared_ptr<tiled::Tileset const> value;
    };
    mutable std::mutex cacheMutex_;
    mutable HashLruCache<String, std::shared_ptr<tiled::Tileset const>> tilesetCache_;
    mutable std::vector<std::shared_ptr<Load>> loads_;
};

namespace tiled {
template <typename T>
struct PropertyConverter {
    [[nodiscard]] static std::expected<T, StarException> to(String const& propertyValue) {
        return lexical_cast<T>(propertyValue);
    }
    [[nodiscard]] static std::expected<String, StarException> from(T const& propertyValue) {
        return Star::to_string(propertyValue);
    }
};
template <>
struct PropertyConverter<Json> {
    [[nodiscard]] static std::expected<Json, StarException> to(String const& propertyValue);
    [[nodiscard]] static std::expected<String, StarException> from(Json const& propertyValue);
};
template <>
struct PropertyConverter<String> {
    [[nodiscard]] static std::expected<String, StarException> to(String const& propertyValue);
    [[nodiscard]] static std::expected<String, StarException> from(String const& propertyValue);
};
template <typename T>
[[nodiscard]] std::expected<T, StarException> get_property(Json const& properties,
                                                           String const& propertyName) {
    auto text = json_detail::string_field(properties, propertyName);
    if (!text)
        return std::unexpected(std::move(text.error()));
    return PropertyConverter<T>::to(text->get());
}
template <typename T, bool nullIsMissing = true>
[[nodiscard]] std::expected<std::optional<T>, StarException>
opt_property(Json const& properties, String const& propertyName) {
    auto value = properties.find(propertyName);
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (!*value || (nullIsMissing && (*value)->get().is_null()))
        return std::optional<T>{};
    auto text = (*value)->get().string_ref();
    if (!text)
        return std::unexpected(std::move(text.error()));
    auto converted = PropertyConverter<T>::to(text->get());
    if (!converted)
        return std::unexpected(std::move(converted.error()));
    return std::optional<T>(std::move(*converted));
}
template <typename T>
[[nodiscard]] std::expected<Json, StarException>
set_property(Json const& properties, String const& propertyName, T const& propertyValue) {
    auto value = PropertyConverter<T>::from(propertyValue);
    if (!value)
        return std::unexpected(std::move(value.error()));
    return properties.set(propertyName, std::move(*value));
}
template <typename T>
[[nodiscard]] std::expected<T, StarException> Properties::get(String const& name) const {
    return get_property<T>(properties_, name);
}
template <typename T>
[[nodiscard]] std::expected<std::optional<T>, StarException>
Properties::opt(String const& name) const {
    return opt_property<T>(properties_, name);
}
template <typename T>
[[nodiscard]] std::expected<void, StarException> Properties::set(String const& name,
                                                                 T const& propertyValue) {
    auto updated = set_property(properties_, name, propertyValue);
    if (!updated)
        return std::unexpected(std::move(updated.error()));
    properties_ = std::move(*updated);
    return {};
}
}  // namespace tiled
}  // namespace Star

export module star.tileset_database;
export namespace Star {
using ::Star::TilesetDatabase;
}
export namespace Star::tiled {
using ::Star::tiled::LAYER_NAMES;
using ::Star::tiled::Properties;
using ::Star::tiled::Tile;
using ::Star::tiled::Tileset;
using ::Star::tiled::PropertyConverter;
using ::Star::tiled::get_property;
using ::Star::tiled::opt_property;
using ::Star::tiled::set_property;
}  // namespace Star::tiled
