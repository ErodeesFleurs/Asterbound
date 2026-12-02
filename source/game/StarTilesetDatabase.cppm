module;
import std;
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
namespace Tiled {
extern std::expected<EnumMap<TileLayer>, StarException> const layer_names;

// Tiled stores property values as strings, including encoded JSON values.
class Properties {
public:
    Properties();
    Properties(Json const& json);
    Json to_json() const;
    [[nodiscard]] std::expected<Properties, StarException> inherit(Json const& properties) const;
    [[nodiscard]] std::expected<Properties, StarException>
    inherit(Properties const& properties) const;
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

class Tile : public Dungeon::Tile {
public:
    [[nodiscard]] static std::expected<std::shared_ptr<Tile>, StarException>
    create(Root& root, Properties const& properties, TileLayer layer, bool flip_x = false);
    Properties properties;
private:
    explicit Tile(Properties const& properties) : properties(properties) {}
    [[nodiscard]] std::expected<void, StarException> init(Root& root, TileLayer layer, bool flip_x);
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
    List<std::shared_ptr<Tile const>> tiles_back_, tiles_front_;
};
}  // namespace Tiled

class TilesetDatabase {
public:
    [[nodiscard]] static std::expected<std::shared_ptr<TilesetDatabase>, StarException>
    create(Root& root);
    [[nodiscard]] std::expected<std::shared_ptr<Tiled::Tileset const>, StarException>
    get(String const& path) const;
private:
    explicit TilesetDatabase(Root& root) : root_(root) {}
    [[nodiscard]] std::expected<std::shared_ptr<Tiled::Tileset const>, StarException>
    read_tileset(String const& path) const;
    Root& root_;
    mutable std::mutex cache_mutex_;
    mutable HashLruCache<String, std::shared_ptr<Tiled::Tileset const>> tileset_cache_;
};

namespace Tiled {
template <typename T>
struct PropertyConverter {
    [[nodiscard]] static std::expected<T, StarException> to(String const& property_value) {
        return lexical_cast<T>(property_value);
    }
    [[nodiscard]] static std::expected<String, StarException> from(T const& property_value) {
        return Star::to_string(property_value);
    }
};
template <>
struct PropertyConverter<Json> {
    [[nodiscard]] static std::expected<Json, StarException> to(String const& property_value);
    [[nodiscard]] static std::expected<String, StarException> from(Json const& property_value);
};
template <>
struct PropertyConverter<String> {
    [[nodiscard]] static std::expected<String, StarException> to(String const& property_value);
    [[nodiscard]] static std::expected<String, StarException> from(String const& property_value);
};
template <typename T>
[[nodiscard]] std::expected<T, StarException> get_property(Json const& properties,
                                                           String const& property_name) {
    auto value = properties.get(property_name);
    if (!value)
        return std::unexpected(std::move(value.error()));
    auto text = value->to_string();
    if (!text)
        return std::unexpected(std::move(text.error()));
    return PropertyConverter<T>::to(*text);
}
template <typename T>
[[nodiscard]] std::expected<std::optional<T>, StarException>
opt_property(Json const& properties, String const& property_name) {
    auto value = properties.opt_string(property_name);
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (!*value)
        return std::optional<T>{};
    auto converted = PropertyConverter<T>::to(**value);
    if (!converted)
        return std::unexpected(std::move(converted.error()));
    return std::optional<T>(std::move(*converted));
}
template <typename T>
[[nodiscard]] std::expected<Json, StarException>
set_property(Json const& properties, String const& property_name, T const& property_value) {
    auto value = PropertyConverter<T>::from(property_value);
    if (!value)
        return std::unexpected(std::move(value.error()));
    return properties.set(property_name, std::move(*value));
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
                                                                 T const& property_value) {
    auto updated = set_property(properties_, name, property_value);
    if (!updated)
        return std::unexpected(std::move(updated.error()));
    properties_ = std::move(*updated);
    return {};
}
}  // namespace Tiled
}  // namespace Star

export module star.tileset_database;
export namespace Star {
using ::Star::TilesetDatabase;
}
export namespace Star::Tiled {
using ::Star::Tiled::layer_names;
using ::Star::Tiled::Properties;
using ::Star::Tiled::Tile;
using ::Star::Tiled::Tileset;
using ::Star::Tiled::PropertyConverter;
using ::Star::Tiled::get_property;
using ::Star::Tiled::opt_property;
using ::Star::Tiled::set_property;
}  // namespace Star::Tiled
