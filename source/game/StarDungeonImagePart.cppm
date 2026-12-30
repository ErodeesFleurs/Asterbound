module;
import std;
import star.assets;
import star.bi_map;
import star.dungeon_generator;
import star.format;
import star.image;
import star.json;
import star.list;
import star.map;
import star.root;
import star.string;
import star.vector;

export module star.dungeon_image_part;

export namespace Star::dungeon {

class ImageTileset;

class ImagePartReader : public PartReader {
    struct ImageLayer {
        String path;
        std::shared_ptr<Image const> image;
    };
public:
    ImagePartReader(Root& root, std::shared_ptr<ImageTileset const> tileset)
        : root_(root),
          tileset_(std::move(tileset)) {}

    [[nodiscard]] std::expected<void, StarException> read_asset(String const& asset) override;
    Vec2U size() const override;

    [[nodiscard]] std::expected<void, StarException>
    for_each_tile(TileCallback const& callback) const override;
    [[nodiscard]] std::expected<void, StarException>
    for_each_tile_at(Vec2I pos, TileCallback const& callback) const override;
private:
    Root& root_;
    List<ImageLayer> images_;
    std::shared_ptr<ImageTileset const> tileset_;
};

class ImageTileset {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    explicit ImageTileset(ConstructionKey) {}
    [[nodiscard]] static std::expected<std::shared_ptr<ImageTileset>, StarException>
    create(Root& root, Json const& tileset);

    [[nodiscard]] std::optional<std::reference_wrapper<Tile const>> find_tile(Vec4B color) const;
private:
    Map<std::uint32_t, Tile> tiles_;
};

}  // namespace Star::dungeon

namespace Star::dungeon {

namespace {

struct TileLookup {
    Vec4B color{};
    std::optional<std::reference_wrapper<Tile const>> tile;
};

std::uint32_t rgb_key(Vec4B color) {
    return (std::uint32_t{color[2]} << 16) | (std::uint32_t{color[1]} << 8) | color[0];
}

// Both callers check against this layer's dimensions. Match Image::get's
// raw channel order rather than converting BGR to RGB.
std::expected<bool, StarException> visit_pixel(String const& path, Image const& image,
                                               ImageTileset const& tileset, Vec2I pos,
                                               TileLookup& last, TileCallback const& callback) {
    auto const x = static_cast<unsigned>(pos.x());
    auto const y = static_cast<unsigned>(pos.y());
    auto const channels = image.bytes_per_pixel();
    auto const color = channels == 4   ? image.get32(x, y)
                       : channels == 3 ? Vec4B(image.get24(x, y), 255)
                                       : Vec4B{};
    if (!last.tile || color != last.color) {
        last.tile = tileset.find_tile(color);
        if (!last.tile)
            return std::unexpected(DungeonException::format("Dungeon image {} uses unknown tile "
                                                            "color #{:02x}{:02x}{:02x}{:02x} at {}",
                                                            path, color[0], color[1], color[2],
                                                            color[3], pos));
        last.color = color;
    }
    if (!callback)
        return std::unexpected(DungeonException("Empty dungeon tile callback"));
    return callback(pos, last.tile->get());
}

}  // namespace

[[nodiscard]] std::expected<void, StarException> ImagePartReader::read_asset(String const& asset) {
    auto assets = root_.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto image = (*assets)->image(asset);
    if (!image)
        return std::unexpected(std::move(image.error()));
    constexpr auto MAX_IMAGE_EXTENT = static_cast<std::size_t>(std::numeric_limits<int>::max()) + 1;
    if ((*image)->width() > MAX_IMAGE_EXTENT || (*image)->height() > MAX_IMAGE_EXTENT)
        return std::unexpected(
            DungeonException("Dungeon image tiles are outside the coordinate range"));
    images_.emplace_back(asset, std::move(*image));
    return {};
}

Vec2U ImagePartReader::size() const {
    if (images_.empty())
        return Vec2U{0, 0};
    return images_[0].image->size();
}

[[nodiscard]] std::expected<void, StarException>
ImagePartReader::for_each_tile(TileCallback const& callback) const {
    TileLookup last;
    for (auto const& [path, image] : images_) {
        for (unsigned y = 0; y < image->height(); ++y) {
            for (unsigned x = 0; x < image->width(); ++x) {
                // read_asset bounds both zero-based coordinates by INT_MAX.
                Vec2I pos{static_cast<int>(x), static_cast<int>(y)};
                auto result = visit_pixel(path, *image, *tileset_, pos, last, callback);
                if (!result)
                    return std::unexpected(std::move(result.error()));
                if (*result)
                    return {};
            }
        }
    }
    return {};
}

[[nodiscard]] std::expected<void, StarException>
ImagePartReader::for_each_tile_at(Vec2I pos, TileCallback const& callback) const {
    if (pos.x() < 0 || pos.y() < 0)
        return {};
    TileLookup last;
    for (auto const& [path, image] : images_) {
        if (static_cast<unsigned>(pos.x()) >= image->width() ||
            static_cast<unsigned>(pos.y()) >= image->height())
            continue;
        auto result = visit_pixel(path, *image, *tileset_, pos, last, callback);
        if (!result)
            return std::unexpected(std::move(result.error()));
        if (*result)
            return {};
    }
    return {};
}

namespace {

std::expected<Vec4B, StarException> read_color(Json const& value, std::string_view field) {
    auto array = value.array_ref();
    if (!array || array->get().size() != 4)
        return std::unexpected(
            DungeonException::format("Dungeon image '{}' requires four RGBA channels", field));
    Vec4B color;
    for (unsigned i = 0; i < 4; ++i) {
        auto channel = array->get()[i].exact_int();
        if (!channel || !std::in_range<std::uint8_t>(*channel))
            return std::unexpected(
                DungeonException::
                    format("Dungeon image '{}' channel {} must be an integer in 0..255", field, i));
        color[i] = static_cast<std::uint8_t>(*channel);
    }
    return color;
}

String connector_color_value(Vec4B const& color) {
    return Star::format("{},{},{},{}", color[0], color[1], color[2], color[3]);
}

std::expected<Tile, StarException> read_tile(Root& root, JsonObject const& tile, Vec4B color) {
    Tile result;
    if (auto brush = tile.find_ref("brush")) {
        auto brushes = Brush::read_brushes(root, brush->get());
        if (!brushes)
            return std::unexpected(std::move(brushes.error()));
        result.brushes = std::move(*brushes);
    }
    if (auto rule = tile.find_ref("rules")) {
        auto rules = Rule::read_rules(root, rule->get());
        if (!rules)
            return std::unexpected(std::move(rules.error()));
        result.rules = std::move(*rules);
    }
    if (auto connectorDef = tile.find_ref("connector")) {
        auto enabled = connectorDef->get().as<bool>();
        if (!enabled)
            return std::unexpected(std::move(enabled.error()));
        if (*enabled) {
            TileConnector connector;
            connector.forwardOnly = false;
            if (auto forward = tile.find_ref("connectForwardOnly")) {
                auto value = forward->get().as<bool>();
                if (!value)
                    return std::unexpected(std::move(value.error()));
                connector.forwardOnly = *value;
            }
            if (auto custom = tile.find_ref("connector-value")) {
                if (custom->get().is_type(Json::Type::String)) {
                    auto text = custom->get().as<String>();
                    if (!text)
                        return std::unexpected(std::move(text.error()));
                    connector.value = std::move(*text);
                } else {
                    auto customColor = read_color(custom->get(), "connector-value");
                    if (!customColor)
                        return std::unexpected(std::move(customColor.error()));
                    connector.value = connector_color_value(*customColor);
                }
            } else {
                connector.value = connector_color_value(color);
            }
            if (auto direction = tile.find_ref("direction")) {
                auto text = direction->get().string_ref();
                if (!text)
                    return std::unexpected(std::move(text.error()));
                auto parsed = enum_value<DUNGEON_DIRECTION_NAMES>(text->get());
                if (!parsed)
                    return std::unexpected(std::move(parsed.error()));
                connector.direction = *parsed;
            }
            result.connector = std::move(connector);
        }
    }
    return result;
}

}  // namespace

[[nodiscard]] std::expected<std::shared_ptr<ImageTileset>, StarException>
ImageTileset::create(Root& root, Json const& tileset) {
    auto definitions = tileset.array_ref();
    if (!definitions)
        return std::unexpected(std::move(definitions.error()));
    auto result = std::make_shared<ImageTileset>(ConstructionKey{});
    for (Json const& definition : definitions->get()) {
        auto object = definition.object_ref();
        if (!object)
            return std::unexpected(std::move(object.error()));
        auto value = object->get().get("value");
        if (!value)
            return std::unexpected(std::move(value.error()));
        auto color = read_color(value->get(), "value");
        if (!color)
            return std::unexpected(std::move(color.error()));
        auto tile = read_tile(root, object->get(), *color);
        if (!tile)
            return std::unexpected(std::move(tile.error()));
        // Even unused and duplicate definitions parse their brushes in order.
        // Only opaque keys can be referenced by a pixel; first definition wins.
        if ((*color)[3] == 255)
            result->tiles_.insert(rgb_key(*color), std::move(*tile));
    }
    return result;
}

std::optional<std::reference_wrapper<Tile const>> ImageTileset::find_tile(Vec4B color) const {
    return color[3] == 255 ? tiles_.find_ref(rgb_key(color)) : std::nullopt;
}
}  // namespace Star::dungeon
