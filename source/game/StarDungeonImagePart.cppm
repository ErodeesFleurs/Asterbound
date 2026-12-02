module;
import star.json;
import star.json_extra;
import star.data_stream;
import star.bi_map;
import star.vector;
import star.game_types;
import star.random;
import star.set;
import star.thread;
import star.ordered_map;
import star.lru_cache;
import star.io_device;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.optional;
import star.string;
import star.map;
import star.format;
import star.casting;
import star.image;


import star.item_descriptor;
import star.world_geometry;
import star.dungeon_generator;
import star.asset_source;
import star.assets;
import star.configuration;
import star.root;

export module star.dungeon_image_part;

export namespace Star::Dungeon {

class ImageTileset;

class ImagePartReader : public PartReader {
  Root& root_;
public:
  ImagePartReader(Root& root, std::shared_ptr<ImageTileset const> tileset)
      : root_(root), tileset_(std::move(tileset)) {}

  [[nodiscard]] std::expected<void, StarException> read_asset(String const& asset) override;
  Vec2U size() const override;

  [[nodiscard]] std::expected<void, StarException> for_each_tile(TileCallback const& callback) const override;
  [[nodiscard]] std::expected<void, StarException> for_each_tile_at(Vec2I pos,
                                                                    TileCallback const& callback) const override;

private:
  List<std::pair<String, std::shared_ptr<Image const>>> images_;
  std::shared_ptr<ImageTileset const> tileset_;
};

class ImageTileset {
public:
  [[nodiscard]] static std::expected<std::shared_ptr<ImageTileset>, StarException> create(Root& root, Json const& tileset);

  [[nodiscard]] std::expected<std::optional<std::reference_wrapper<Tile const>>, StarException> get_tile(Vec4B color) const;

private:
  ImageTileset() = default;
  unsigned color_as_int(Vec4B color) const;

  Map<unsigned, Tile> tiles_;
};

}

namespace Star {

namespace Dungeon {

  [[nodiscard]] std::expected<void, StarException> ImagePartReader::read_asset(String const& asset) {
    auto assets = root_.assets();
    if (!assets) return std::unexpected(std::move(assets.error()));
    auto image = (*assets)->image(asset);
    if (!image) return std::unexpected(std::move(image.error()));
    constexpr auto max_size = static_cast<std::size_t>(std::numeric_limits<int>::max()) + 1;
    if ((*image)->width() > max_size || (*image)->height() > max_size)
      return std::unexpected(DungeonException("Dungeon image tiles are outside the coordinate range"));
    images_.push_back(std::make_pair(asset, std::move(*image)));
    return {};
  }

  Vec2U ImagePartReader::size() const {
    if (images_.empty())
      return Vec2U{0, 0};
    return images_[0].second->size();
  }

  [[nodiscard]] std::expected<void, StarException> ImagePartReader::for_each_tile(TileCallback const& callback) const {
    for (auto const& entry : images_) {
      auto const& image = entry.second;
      for (std::size_t y = 0; y < image->height(); y++) {
        for (std::size_t x = 0; x < image->width(); x++) {
          auto color = image->get(x, y);
          if (!color) return std::unexpected(std::move(color.error()));
          auto tile = tileset_->get_tile(*color);
          if (!tile) return std::unexpected(std::move(tile.error()));
          if (!*tile)
            return std::unexpected(StarException::format("Dungeon image {} uses unknown tile color: #{:02x}{:02x}{:02x}{:02x}",
                entry.first, (*color)[0], (*color)[1], (*color)[2], (*color)[3]));
          if (!callback) return std::unexpected(DungeonException("Empty dungeon tile callback"));
          auto result = callback(Vec2I(x, y), (*tile)->get());
          if (!result) return std::unexpected(std::move(result.error()));
          if (*result) return {};
        }
      }
    }
    return {};
  }

  [[nodiscard]] std::expected<void, StarException> ImagePartReader::for_each_tile_at(Vec2I pos, TileCallback const& callback) const {
    for (auto const& entry : images_) {
      auto color = entry.second->get(pos.x(), pos.y());
      if (!color) return std::unexpected(std::move(color.error()));
      auto tile = tileset_->get_tile(*color);
      if (!tile) return std::unexpected(std::move(tile.error()));
      if (!*tile)
        return std::unexpected(StarException::format("Dungeon image {} uses unknown tile color: #{:02x}{:02x}{:02x}{:02x}",
            entry.first, (*color)[0], (*color)[1], (*color)[2], (*color)[3]));
      if (!callback) return std::unexpected(DungeonException("Empty dungeon tile callback"));
      auto result = callback(pos, (*tile)->get());
      if (!result) return std::unexpected(std::move(result.error()));
      if (*result) return {};
    }
    return {};
  }

  String connector_color_value(Vec4B const& color) {
    return Star::format("{},{},{},{}", color[0], color[1], color[2], color[3]);
  }

  [[nodiscard]] std::expected<Tile, StarException> variant_map_to_tile(Root& root, JsonObject const& tile) {
    Tile result;
    if (auto brush = tile.maybe("brush")) {
      auto brushes = Brush::read_brushes(root, *brush);
      if (!brushes) return std::unexpected(std::move(brushes.error()));
      result.brushes = std::move(*brushes);
    }
    if (auto rule = tile.maybe("rules")) {
      auto rules = Rule::read_rules(root, *rule);
      if (!rules) return std::unexpected(std::move(rules.error()));
      result.rules = std::move(*rules);
    }
    if (auto connector_def = tile.maybe("connector")) {
      auto enabled = connector_def->to_bool();
      if (!enabled) return std::unexpected(std::move(enabled.error()));
      if (*enabled) {
        TileConnector connector;
        connector.forward_only = false;
        if (auto forward = tile.maybe("connectForwardOnly")) {
          auto value = forward->to_bool();
          if (!value) return std::unexpected(std::move(value.error()));
          connector.forward_only = *value;
        }
        auto value = tile.get("value");
        if (!value) return std::unexpected(std::move(value.error()));
        Json connector_value = value->get();
        if (auto custom_value = tile.maybe("connector-value"))
          connector_value = *custom_value;
        if (connector_value.is_type(Json::Type::String)) {
          auto text = connector_value.to_string();
          if (!text) return std::unexpected(std::move(text.error()));
          connector.value = std::move(*text);
        } else {
          auto color = json_to_vec4b(connector_value);
          if (!color) return std::unexpected(std::move(color.error()));
          connector.value = connector_color_value(*color);
        }
        if (auto direction = tile.maybe("direction")) {
          auto text = direction->to_string();
          if (!text) return std::unexpected(std::move(text.error()));
          auto parsed = enum_value<dungeon_direction_names>(*text);
          if (!parsed) return std::unexpected(std::move(parsed.error()));
          connector.direction = *parsed;
        }
        result.connector = std::move(connector);
      }
    }
    return result;
  }

  [[nodiscard]] std::expected<std::shared_ptr<ImageTileset>, StarException> ImageTileset::create(Root& root, Json const& tileset) {
    auto result = std::shared_ptr<ImageTileset>(new ImageTileset);
    auto definitions = tileset.iterate_array();
    if (!definitions) return std::unexpected(std::move(definitions.error()));
    for (Json const& definition : *definitions) {
      auto value = definition.get("value");
      if (!value) return std::unexpected(std::move(value.error()));
      auto color = json_to_vec4b(*value);
      if (!color) return std::unexpected(std::move(color.error()));
      auto object = definition.to_object();
      if (!object) return std::unexpected(std::move(object.error()));
      auto tile = variant_map_to_tile(root, *object);
      if (!tile) return std::unexpected(std::move(tile.error()));
      result->tiles_.insert(result->color_as_int(*color), std::move(*tile));
    }
    return result;
  }

  [[nodiscard]] std::expected<std::optional<std::reference_wrapper<Tile const>>, StarException> ImageTileset::get_tile(Vec4B color) const {
    if (color[3] == 0)
      color = Vec4B(255, 255, 255, 0);
    if (color[3] != 255)
      return std::nullopt;
    auto tile = tiles_.get(color_as_int(color));
    if (!tile) return std::unexpected(std::move(tile.error()));
    return std::optional{*tile};
  }

  unsigned ImageTileset::color_as_int(Vec4B color) const {
    if ((color[3] != 0) && (color[3] != 255)) {
      if constexpr (Star::debug_enabled) {
        Star::star_assert_failed((false));
      }
      return 0;
    }
    if (color[3] == 0)
      color = Vec4B(255, 255, 255, 0);
    return (static_cast<unsigned>(color[2]) << 16) | (static_cast<unsigned>(color[1]) << 8)
      | static_cast<unsigned>(color[0]);
  }
}

}
