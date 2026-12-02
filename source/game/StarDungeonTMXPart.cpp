module;
import star.memory;
import star.json;
import star.json_extra;
import star.byte_array;
import star.data_stream_devices;

using ZSTD_CCtx = struct ZSTD_CCtx_s;
using ZSTD_DCtx = struct ZSTD_DCtx_s;
using ZSTD_DStream = ZSTD_DCtx;
using ZSTD_CStream = ZSTD_CCtx;
import star.zstd_compression;
import star.string;
import star.encode;
import star.ordered_map;
import star.bi_map;
import star.thread;
import star.io_device;
import star.list;
import star.rect;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.directives;
import star.asset_path;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.format;
import star.optional;
import star.vector;
import star.math_common;
import star.game_types;
import star.casting;
import star.lexical_cast;
import star.image;
import star.random;
import star.set;
import star.lru_cache;

import star.asset_source;
import star.assets;
import star.configuration;
import star.root;
import star.item_descriptor;
import star.world_geometry;
import star.dungeon_generator;

module star.dungeon_tmx_part;
import star.tileset_database;
import star.compression;
import star.object_database;

namespace Star::Dungeon {

namespace {
using WideTmxPosition = Vector<std::int64_t, 2>;

bool tmx_position_fits(WideTmxPosition pos) {
    return std::in_range<int>(pos.x()) && std::in_range<int>(pos.y());
}

DungeonException invalid_tmx_position() {
    return DungeonException("TMX tile position is outside the coordinate range");
}

std::expected<std::optional<Json>, StarException> read_tmx_properties(Json const& tmx) {
    auto property = tmx.find("properties");
    if (!property)
        return std::unexpected(std::move(property.error()));
    if (!*property || (*property)->get().is_null())
        return std::nullopt;

    auto const& json = (*property)->get();
    if (json.type() != Json::Type::Array) {
        auto object = json.object_ref();
        if (!object)
            return std::unexpected(std::move(object.error()));
        if (object->get().empty())
            return std::nullopt;
        return std::optional<Json>(json);
    }

    auto array = json.array_ref();
    if (!array)
        return std::unexpected(std::move(array.error()));
    if (array->get().empty())
        return std::nullopt;
    JsonObject converted;
    for (auto const& entry : array->get()) {
        auto name = entry.get_string("name");
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto value = entry.get("value");
        if (!value)
            return std::unexpected(std::move(value.error()));
        converted.set(std::move(*name), std::move(*value));
    }
    return std::optional<Json>(std::in_place, std::move(converted));
}
}  // namespace

std::expected<bool, StarException> TmxMap::for_each_tile(TileCallback const& callback) const {
    for (auto const& layer : tile_layers()) {
        auto result = layer.for_each_tile(*this, callback);
        if (!result)
            return std::unexpected(std::move(result.error()));
        if (*result)
            return true;
    }
    for (auto const& group : object_groups()) {
        auto result = group.for_each_tile(*this, callback);
        if (!result)
            return std::unexpected(std::move(result.error()));
        if (*result)
            return true;
    }
    return false;
}

std::expected<bool, StarException> TmxTileLayer::for_each_tile(TmxMap const& map,
                                                               TileCallback const& callback) const {
    auto const row_origin = static_cast<std::int64_t>(map.height()) - 1;
    if (!std::in_range<int>(row_origin - rect_.y_min()) ||
        !std::in_range<int>(row_origin - rect_.y_max()))
        return std::unexpected(invalid_tmx_position());
    auto const& tilesets = map.tilesets();
    auto gid = tile_data_.begin();
    for (std::int64_t y = rect_.y_min(); y <= rect_.y_max(); ++y) {
        auto const local_y = static_cast<int>(row_origin - y);
        for (std::int64_t x = rect_.x_min(); x <= rect_.x_max(); ++x) {
            auto tile = tilesets.get_tile(*gid++, layer_);
            if (!tile)
                return std::unexpected(std::move(tile.error()));
            if (!callback)
                return std::unexpected(DungeonException("Empty dungeon tile callback"));
            auto result = callback(Vec2I(x, local_y), tile->get());
            if (!result)
                return std::unexpected(std::move(result.error()));
            if (*result)
                return true;
        }
    }
    return false;
}

std::expected<bool, StarException>
TmxObjectGroup::for_each_tile(TmxMap const& map, TileCallback const& callback) const {
    for (auto const& object : objects()) {
        auto result = object.for_each_tile(map, callback);
        if (!result)
            return std::unexpected(std::move(result.error()));
        if (*result)
            return true;
    }
    return false;
}

std::expected<bool, StarException> TmxObject::for_each_tile(TmxMap const& map,
                                                            TileCallback const& callback) const {
    return visit_tiles(map, {}, callback);
}

std::expected<bool, StarException> TmxObject::visit_tiles(TmxMap const& map,
                                                          std::optional<Vec2I> query,
                                                          TileCallback const& callback) const {
    auto emit = [&](Vec2I position) -> std::expected<bool, StarException> {
        if (query && *query != position)
            return false;
        if (!callback)
            return std::unexpected(DungeonException("Empty dungeon tile callback"));
        return callback(position, tile());
    };
    auto emit_offset = [&](WideTmxPosition position) -> std::expected<bool, StarException> {
        if (!tmx_position_fits(position))
            return std::unexpected(invalid_tmx_position());
        return emit(Vec2I(position));
    };
    auto const height = static_cast<std::int64_t>(map.height());
    if (kind_ == ObjectKind::Stagehand) {
        auto const x_sum = static_cast<std::int64_t>(rect_.x_min()) + rect_.x_max();
        auto const y_sum = static_cast<std::int64_t>(rect_.y_min()) + rect_.y_max();
        // X truncates toward zero, but Tiled's bottom-anchored Y rounds up.
        auto const center_y = y_sum / 2 + (y_sum % 2 > 0);
        return emit_offset({x_sum / 2, height - center_y});
    }
    if (kind_ == ObjectKind::Tile)
        return emit_offset({pos().x(), height - pos().y()});
    if (kind_ == ObjectKind::Rectangle) {
        if (query) {
            auto const y = height - 1 - query->y();
            if (query->x() < rect_.x_min() || query->x() >= rect_.x_max() || y < rect_.y_min() ||
                y >= rect_.y_max())
                return false;
            return emit(*query);
        }
        if (rect_.x_min() == rect_.x_max() || rect_.y_min() == rect_.y_max())
            return false;
        auto const row_origin = height - 1;
        if (!std::in_range<int>(row_origin - rect_.y_min()) ||
            !std::in_range<int>(row_origin - (rect_.y_max() - 1)))
            return std::unexpected(invalid_tmx_position());
        for (int x = rect_.min().x(); x < rect_.max().x(); ++x) {
            for (int y = rect_.min().y(); y < rect_.max().y(); ++y) {
                auto result = emit(Vec2I(x, row_origin - y));
                if (!result)
                    return std::unexpected(std::move(result.error()));
                if (*result)
                    return true;
            }
        }
        return false;
    }
    if constexpr (Star::debug_enabled)
        Star::star_assert_failed((kind_ == ObjectKind::Polyline));
    for (Vec2I point : polyline_) {
        auto result = emit_offset({static_cast<std::int64_t>(rect_.x_min()) + point.x(),
                                   height - 1 - rect_.y_min() - point.y()});
        if (!result)
            return std::unexpected(std::move(result.error()));
        if (*result)
            return true;
    }
    return false;
}

std::expected<bool, StarException> TmxMap::for_each_tile_at(Vec2I pos,
                                                            TileCallback const& callback) const {
    for (auto const& layer : tile_layers()) {
        auto result = layer.for_each_tile_at(pos, *this, callback);
        if (!result)
            return std::unexpected(std::move(result.error()));
        if (*result)
            return true;
    }
    for (auto const& group : object_groups()) {
        auto result = group.for_each_tile_at(pos, *this, callback);
        if (!result)
            return std::unexpected(std::move(result.error()));
        if (*result)
            return true;
    }
    return false;
}

std::expected<bool, StarException>
TmxTileLayer::for_each_tile_at(Vec2I pos, TmxMap const& map, TileCallback const& callback) const {
    auto const y = static_cast<std::int64_t>(map.height()) - 1 - pos.y();
    auto index = tile_index(pos.x(), y);
    if (!index)
        return false;
    auto tile = map.tilesets().get_tile(tile_data_[*index], layer_);
    if (!tile)
        return std::unexpected(std::move(tile.error()));
    if (!callback)
        return std::unexpected(DungeonException("Empty dungeon tile callback"));
    return callback(pos, tile->get());
}

std::expected<bool, StarException>
TmxObjectGroup::for_each_tile_at(Vec2I pos, TmxMap const& map, TileCallback const& callback) const {
    for (auto const& object : objects()) {
        auto result = object.for_each_tile_at(pos, map, callback);
        if (!result)
            return std::unexpected(std::move(result.error()));
        if (*result)
            return true;
    }
    return false;
}

std::expected<bool, StarException> TmxObject::for_each_tile_at(Vec2I pos, TmxMap const& map,
                                                               TileCallback const& callback) const {
    return visit_tiles(map, pos, callback);
}

std::expected<TmxTileLayer, StarException> TmxTileLayer::create(Json const& layer) {
    TmxTileLayer result;
    auto width = layer.get_int("width");
    if (!width)
        return std::unexpected(std::move(width.error()));
    auto height = layer.get_int("height");
    if (!height)
        return std::unexpected(std::move(height.error()));
    auto x = layer.get_int("x", 0);
    if (!x)
        return std::unexpected(std::move(x.error()));
    auto y = layer.get_int("y", 0);
    if (!y)
        return std::unexpected(std::move(y.error()));
    // Finite tile layers have a nonempty inclusive RectI. Validate before
    // narrowing, including the last tile at an offset origin.
    if (*width <= 0 || *height <= 0 || !std::in_range<int>(*width) ||
        !std::in_range<int>(*height) || !std::in_range<int>(*x) || !std::in_range<int>(*y) ||
        !std::in_range<int>(*x + *width - 1) || !std::in_range<int>(*y + *height - 1))
        return std::unexpected(StarException("Invalid TMX tile layer dimensions or bounds"));
    auto area = static_cast<std::uint64_t>(*width) * static_cast<std::uint64_t>(*height);
    if (area > std::numeric_limits<std::size_t>::max() / sizeof(std::uint32_t))
        return std::unexpected(StarException("TMX tile layer byte size is not representable"));
    auto byte_count = static_cast<std::size_t>(area) * sizeof(std::uint32_t);
    result.rect_ = RectI(Vec2I(*x, *y), Vec2I(*x + *width - 1, *y + *height - 1));
    auto name = layer.get_string("name");
    if (!name)
        return std::unexpected(std::move(name.error()));
    result.name_ = std::move(*name);
    if (!Tiled::layer_names)
        return std::unexpected(Tiled::layer_names.error());
    auto tile_layer = Tiled::layer_names->get_left(result.name_);
    if (!tile_layer)
        return std::unexpected(std::move(tile_layer.error()));
    result.layer_ = tile_layer->get();
    auto compressed = layer.contains("compression");
    if (!compressed)
        return std::unexpected(std::move(compressed.error()));
    if (!*compressed) {
        auto json = layer.get("data");
        if (!json)
            return std::unexpected(std::move(json.error()));
        auto data = json->array_ref();
        if (!data)
            return std::unexpected(std::move(data.error()));
        if (data->get().size() != area)
            return std::unexpected(
                StarException("TMX tile layer GID count does not match its dimensions"));
        result.tile_data_.reserve(static_cast<std::size_t>(area));
        for (Json const& index : data->get()) {
            auto gid = index.to_uint();
            if (!gid)
                return std::unexpected(std::move(gid.error()));
            if (!std::in_range<std::uint32_t>(*gid))
                return std::unexpected(StarException("Invalid TMX layer GID"));
            result.tile_data_.push_back(static_cast<std::uint32_t>(*gid) & ~TileFlip::AllBits);
        }
    } else {
        auto compression = layer.get_string("compression");
        if (!compression)
            return std::unexpected(std::move(compression.error()));
        auto json = layer.get("data");
        if (!json)
            return std::unexpected(std::move(json.error()));
        auto data = json->string_ref();
        if (!data)
            return std::unexpected(std::move(data.error()));
        auto base64_data = base64_decode(data->get().utf8());
        ByteArray bytes;
        if (*compression == "") {
            bytes = std::move(base64_data);
        } else {
            auto decoded = [&]() -> std::expected<ByteArray, StarException> {
                auto limit = std::min(byte_count, max_uncompressed_size);
                if (*compression == "gzip")
                    return decompress_gzip(base64_data, limit);
                if (*compression == "zlib")
                    return decompress(base64_data, limit);
                if (*compression == "zstd")
                    return ZstdCompression::decompress(base64_data, limit);
                return std::unexpected(
                    StarException::format("TMXTileLayer does not support compression mode {}",
                                          *compression));
            }();
            if (!decoded)
                return std::unexpected(std::move(decoded.error()));
            bytes = std::move(*decoded);
        }
        if (bytes.size() != byte_count)
            return std::unexpected(
                StarException("TMX tile layer byte count does not match its dimensions"));
        result.tile_data_.reserve(static_cast<std::size_t>(area));
        auto const payload = std::as_bytes(std::as_const(bytes).span());
        for (std::size_t i = 0; i < byte_count; i += sizeof(std::uint32_t)) {
            auto const gid = std::to_integer<std::uint32_t>(payload[i]) |
                             (std::to_integer<std::uint32_t>(payload[i + 1]) << 8) |
                             (std::to_integer<std::uint32_t>(payload[i + 2]) << 16) |
                             (std::to_integer<std::uint32_t>(payload[i + 3]) << 24);
            result.tile_data_.push_back(gid & ~TileFlip::AllBits);
        }
    }
    return result;
}

std::expected<TmxMap, StarException> TmxMap::create(Root& root, Json const& tmx) {
    auto tile_height = tmx.get_uint("tileheight");
    if (!tile_height)
        return std::unexpected(std::move(tile_height.error()));
    if (*tile_height != 8)
        return std::unexpected(StarException("Invalid tile size"));
    auto tile_width = tmx.get_uint("tilewidth");
    if (!tile_width)
        return std::unexpected(std::move(tile_width.error()));
    if (*tile_width != 8)
        return std::unexpected(StarException("Invalid tile size"));
    auto width = tmx.get_uint("width");
    if (!width)
        return std::unexpected(std::move(width.error()));
    if (!std::in_range<int>(*width))
        return std::unexpected(StarException("Invalid TMX map width"));
    auto height = tmx.get_uint("height");
    if (!height)
        return std::unexpected(std::move(height.error()));
    if (!std::in_range<int>(*height))
        return std::unexpected(StarException("Invalid TMX map height"));
    auto tilesets_json = tmx.get("tilesets");
    if (!tilesets_json)
        return std::unexpected(std::move(tilesets_json.error()));
    auto tilesets = TmxTilesets::create(root, *tilesets_json);
    if (!tilesets)
        return std::unexpected(std::move(tilesets.error()));
    TmxMap result(std::move(*tilesets), static_cast<unsigned>(*width),
                  static_cast<unsigned>(*height));
    auto layer_value = tmx.get("layers");
    if (!layer_value)
        return std::unexpected(std::move(layer_value.error()));
    auto layers = layer_value->array_ref();
    if (!layers)
        return std::unexpected(std::move(layers.error()));
    for (Json const& tmx_layer : layers->get()) {
        auto type = tmx_layer.get_string("type");
        if (!type)
            return std::unexpected(std::move(type.error()));
        if (*type == "tilelayer") {
            auto layer = TmxTileLayer::create(tmx_layer);
            if (!layer)
                return std::unexpected(std::move(layer.error()));
            result.tile_layers_.push_back(std::move(*layer));
        } else if (*type == "objectgroup") {
            auto group = TmxObjectGroup::create(root, tmx_layer, result.tilesets_);
            if (!group)
                return std::unexpected(std::move(group.error()));
            result.object_groups_.push_back(std::move(*group));
        } else {
            return std::unexpected(StarException::format("Unknown layer type '{}'", *type));
        }
    }
    return result;
}

std::optional<std::size_t> TmxTileLayer::tile_index(int x, std::int64_t y) const {
    if (x < rect_.x_min() || x > rect_.x_max() || y < rect_.y_min() || y > rect_.y_max())
        return std::nullopt;
    auto const dx = static_cast<std::size_t>(x - rect_.x_min());
    auto const dy = static_cast<std::size_t>(y - rect_.y_min());
    return dx + dy * width();
}

std::expected<std::reference_wrapper<Tiled::Tile const>, StarException>
TmxTileLayer::get_tile(TmxTilesets const& tilesets, Vec2I pos) const {
    auto index = tile_index(pos.x(), pos.y());
    if (!index)
        return std::cref(tilesets.null_tile());
    return tilesets.get_tile(tile_data_[*index], layer_);
}

[[nodiscard]] static std::expected<String, StarException> tileset_asset_path(String relative_path) {
    // Tiled can reference another package via parent paths; retain the suffix
    // beginning at the last known /tilesets/ segment.
    StringView path(relative_path);
    auto i = path.rfind("/tilesets/", String::CaseInsensitive);
    if (!i)
        return std::unexpected(std::move(i.error()));
    if (*i != npos && *i != 0) {
        auto removed = relative_path.erase(0, *i);
        if (!removed)
            return std::unexpected(std::move(removed.error()));
    }
    return relative_path;
}

std::expected<TmxTilesets, StarException> TmxTilesets::create(Root& root, Json const& tmx) {
    TmxTilesets result;
    auto definitions = tmx.array_ref();
    if (!definitions)
        return std::unexpected(std::move(definitions.error()));
    std::map<std::uint32_t, GidRange> ranges;
    for (Json const& definition : definitions->get()) {
        auto has_source = definition.contains("source");
        if (!has_source)
            return std::unexpected(std::move(has_source.error()));
        if (!*has_source) {
            auto name = definition.opt_string("name");
            if (!name)
                return std::unexpected(std::move(name.error()));
            return std::unexpected(StarException::format("Tiled map has embedded tileset {}",
                                                         Star::output_optional(*name)));
        }
        auto source = definition.get_string("source");
        if (!source)
            return std::unexpected(std::move(source.error()));
        auto path = tileset_asset_path(std::move(*source));
        if (!path)
            return std::unexpected(std::move(path.error()));
        auto database = root.tileset_database();
        if (!database)
            return std::unexpected(std::move(database.error()));
        auto tileset = (*database)->get(*path);
        if (!tileset)
            return std::unexpected(std::move(tileset.error()));
        auto first_gid = definition.get_uint("firstgid");
        if (!first_gid)
            return std::unexpected(std::move(first_gid.error()));
        constexpr std::uint32_t max_gid = ~TileFlip::AllBits;
        if (*first_gid > max_gid)
            return std::unexpected(StarException("TMX tileset firstgid is not representable"));
        auto const count = (*tileset)->size();
        if (count == 0)
            continue;
        auto const first = static_cast<std::uint32_t>(*first_gid);
        if (count - 1 > max_gid - first)
            return std::unexpected(StarException("TMX tileset GID endpoint is not representable"));
        auto const last = first + static_cast<std::uint32_t>(count - 1);
        auto const tileset_index = result.tilesets_.size();
        result.tilesets_.push_back(std::move(*tileset));

        // Later definitions replace the entire range, including unpopulated tiles.
        auto next = ranges.lower_bound(first);
        if (next != ranges.begin()) {
            auto& previous = std::prev(next)->second;
            if (previous.last_gid >= first) {
                auto tail = previous;
                previous.last_gid = first - 1;
                if (tail.last_gid > last) {
                    tail.first_gid = last + 1;
                    next = ranges.emplace_hint(next, tail.first_gid, tail);
                }
            }
        }
        while (next != ranges.end() && next->first <= last) {
            auto tail = next->second;
            next = ranges.erase(next);
            if (tail.last_gid > last) {
                tail.first_gid = last + 1;
                next = ranges.emplace_hint(next, tail.first_gid, tail);
                break;
            }
        }
        ranges.emplace_hint(next, first, GidRange{first, last, first, tileset_index});
    }
    auto null_tile = Tiled::Tile::create(root, Tiled::Properties(), TileLayer::Foreground);
    if (!null_tile)
        return std::unexpected(std::move(null_tile.error()));
    result.null_tile_ = std::move(*null_tile);
    JsonObject empty_back_properties;
    empty_back_properties["clear"] = "true";
    auto empty_back_tile =
        Tiled::Tile::create(root, Tiled::Properties(empty_back_properties), TileLayer::Background);
    if (!empty_back_tile)
        return std::unexpected(std::move(empty_back_tile.error()));
    result.empty_back_tile_ = std::move(*empty_back_tile);
    if (ranges.empty())
        return result;
    result.last_gid_ = ranges.rbegin()->second.last_gid;

    // Index the largest compact prefix directly without allocating slots for
    // distant sparse ranges. The remaining storage is proportional to ranges.
    auto sparse = ranges.begin();
    std::size_t sparse_count = ranges.size();
    std::size_t dense_count = 0;
    std::uint64_t covered = 0;
    std::size_t scanned = 0;
    for (auto it = ranges.begin(); it != ranges.end(); ++it) {
        auto const& range = it->second;
        auto const end = static_cast<std::uint64_t>(range.last_gid) + 1;
        covered += end - range.first_gid;
        ++scanned;
        if (end <= 2 * covered && end <= result.dense_tiles_.max_size()) {
            sparse = std::next(it);
            sparse_count = ranges.size() - scanned;
            dense_count = static_cast<std::size_t>(end);
        }
    }
    auto const empty = GidTiles{std::cref(*result.null_tile_), std::cref(*result.empty_back_tile_)};
    result.dense_tiles_.reserve(dense_count);
    for (auto it = ranges.begin(); it != sparse; ++it) {
        auto const& range = it->second;
        result.dense_tiles_.resize(range.first_gid, empty);
        auto const& tileset = *result.tilesets_[range.tileset_index];
        auto const& foreground = tileset.tiles(TileLayer::Foreground);
        auto const& background = tileset.tiles(TileLayer::Background);
        for (auto gid = range.first_gid; gid <= range.last_gid; ++gid) {
            auto const index = gid - range.tileset_first_gid;
            auto const& front = foreground[index];
            auto const& back = background[index];
            result.dense_tiles_.push_back(GidTiles{front ? std::cref(*front) : empty.foreground,
                                                   back ? std::cref(*back) : empty.background});
        }
    }
    result.sparse_ranges_.reserve(sparse_count);
    for (; sparse != ranges.end(); ++sparse)
        result.sparse_ranges_.push_back(sparse->second);
    return result;
}

std::expected<std::reference_wrapper<Tiled::Tile const>, StarException>
TmxTilesets::get_tile(std::uint32_t gid, TileLayer layer) const {
    auto const foreground = layer == TileLayer::Foreground;
    if (gid < dense_tiles_.size()) {
        auto const& tiles = dense_tiles_[gid];
        return foreground ? tiles.foreground : tiles.background;
    }
    if (!last_gid_ || gid > *last_gid_)
        return std::unexpected(OutOfRangeException(Star::format("out of range list::at({})", gid)));
    auto range = std::ranges::upper_bound(sparse_ranges_, gid, {}, &GidRange::first_gid);
    if (range != sparse_ranges_.begin()) {
        --range;
        if (gid <= range->last_gid) {
            auto const& tileset = *tilesets_[range->tileset_index];
            auto const& tiles =
                tileset.tiles(foreground ? TileLayer::Foreground : TileLayer::Background);
            auto const& tile = tiles[gid - range->tileset_first_gid];
            if (tile)
                return std::cref(*tile);
        }
    }
    return std::cref(foreground ? *null_tile_ : *empty_back_tile_);
}

std::expected<TmxObject, StarException>
TmxObject::create(Root& root, std::optional<Json> const& group_properties, Json const& tmx,
                  TmxTilesets const& tilesets) {
    TmxObject result;
    auto id = tmx.get_uint("id");
    if (!id)
        return std::unexpected(std::move(id.error()));
    auto object_properties = read_tmx_properties(tmx);
    if (!object_properties)
        return std::unexpected(std::move(object_properties.error()));
    auto layer = get_layer(group_properties, *object_properties);
    if (!layer)
        return std::unexpected(std::move(layer.error()));
    auto info = get_tile_object_info(tmx, tilesets, *layer);
    if (!info)
        return std::unexpected(std::move(info.error()));
    // Start at the highest-priority nonempty source; add lower-priority defaults.
    auto properties = [&] {
        if (*object_properties)
            return Tiled::Properties(**object_properties);
        if (*info)
            return (**info).tile_properties.get();
        if (group_properties)
            return Tiled::Properties(*group_properties);
        return Tiled::Properties();
    }();
    if (*object_properties && *info) {
        auto inherited = properties.inherit((**info).tile_properties.get());
        if (!inherited)
            return std::unexpected(std::move(inherited.error()));
        properties = std::move(*inherited);
    }
    if ((*object_properties || *info) && group_properties) {
        auto group = group_properties->object_ref();
        if (group && !group->get().empty()) {
            auto inherited = properties.inherit(*group_properties);
            if (!inherited)
                return std::unexpected(std::move(inherited.error()));
            properties = std::move(*inherited);
        }
    }
    bool flip_x = *info && (((**info).flip_bits & TileFlip::Horizontal) != 0);
    auto kind = get_object_kind(tmx, *object_properties);
    if (!kind)
        return std::unexpected(std::move(kind.error()));
    result.kind_ = *kind;
    auto pos = read_position(tmx);
    if (!pos)
        return std::unexpected(std::move(pos.error()));
    auto image_position = read_image_position(properties);
    if (!image_position)
        return std::unexpected(std::move(image_position.error()));
    auto size = read_size(tmx);
    if (!size)
        return std::unexpected(std::move(size.error()));
    auto const rect_min = WideTmxPosition(*pos) - WideTmxPosition(*image_position);
    auto const rect_max = rect_min + WideTmxPosition(*size);
    if (!tmx_position_fits(rect_min) || !tmx_position_fits(rect_max))
        return std::unexpected(invalid_tmx_position());
    result.rect_ = RectI(Vec2I(rect_min), Vec2I(rect_max));
    JsonObject computed_properties;
    if (*kind == ObjectKind::Stagehand) {
        Vec2I center = result.rect_.center();
        auto area =
            json_from_recti(RectI(result.rect_.min() - center, result.rect_.max() - center)).repr();
        if (!area)
            return std::unexpected(std::move(area.error()));
        computed_properties["broadcastArea"] = std::move(*area);
    }
    auto rotation = tmx.opt_float("rotation");
    if (!rotation)
        return std::unexpected(std::move(rotation.error()));
    if (*rotation && **rotation != 0.0f)
        return std::unexpected(tmx_object_error(*pos, "object is rotated, which is not supported"));
    auto polyline = tmx.find("polyline");
    if (!polyline)
        return std::unexpected(std::move(polyline.error()));
    if (*polyline && !(*polyline)->get().is_null()) {
        auto points = (*polyline)->get().array_ref();
        if (!points)
            return std::unexpected(std::move(points.error()));
        result.polyline_.reserve(points->get().size());
        for (auto const& point : points->get()) {
            auto vertex = read_position(point);
            if (!vertex)
                return std::unexpected(std::move(vertex.error()));
            result.polyline_.push_back(*vertex);
        }
        computed_properties["wire"] = "_polylineWire" + Star::to_string(*id);
        computed_properties["local"] = "true";
    }
    if (!computed_properties.empty()) {
        auto inherited = properties.inherit(Json(std::move(computed_properties)));
        if (!inherited)
            return std::unexpected(std::move(inherited.error()));
        properties = std::move(*inherited);
    }
    auto tile = Tiled::Tile::create(root, properties, *layer, flip_x);
    if (!tile)
        return std::unexpected(std::move(tile.error()));
    result.tile_ = std::move(*tile);
    return result;
}

std::expected<Vec2I, StarException> TmxObject::read_size(Json const& tmx) {
    auto width = tmx.contains("width");
    if (!width)
        return std::unexpected(std::move(width.error()));
    if (*width) {
        auto height = tmx.contains("height");
        if (!height)
            return std::unexpected(std::move(height.error()));
        if (*height) {
            auto w = tmx.get_uint("width");
            if (!w)
                return std::unexpected(std::move(w.error()));
            auto h = tmx.get_uint("height");
            if (!h)
                return std::unexpected(std::move(h.error()));
            auto const x = *w / tile_pixels;
            auto const y = *h / tile_pixels;
            if (!std::in_range<int>(x) || !std::in_range<int>(y))
                return std::unexpected(invalid_tmx_position());
            return Vec2I(x, y);
        }
    }
    return Vec2I();
}

std::expected<Vec2I, StarException>
TmxObject::read_image_position(Tiled::Properties const& properties) {
    auto x = properties.opt<float>("imagePositionX");
    if (!x)
        return std::unexpected(std::move(x.error()));
    auto y = properties.opt<float>("imagePositionY");
    if (!y)
        return std::unexpected(std::move(y.error()));
    auto const dx = std::trunc(static_cast<double>(x->value_or(0)) / tile_pixels);
    auto const dy = std::trunc(-static_cast<double>(y->value_or(0)) / tile_pixels);
    constexpr double min = std::numeric_limits<int>::min(), max = std::numeric_limits<int>::max();
    if (!is_finite(dx) || !is_finite(dy) || dx < min || dx > max || dy < min || dy > max)
        return std::unexpected(invalid_tmx_position());
    return Vec2I(dx, dy);
}

std::expected<ObjectKind, StarException>
TmxObject::get_object_kind(Json const& tmx, std::optional<Json> const& object_properties) {
    if (object_properties) {
        auto stagehand = object_properties->contains("stagehand");
        if (!stagehand)
            return std::unexpected(std::move(stagehand.error()));
        if (*stagehand)
            return ObjectKind::Stagehand;
    }
    auto gid = tmx.contains("gid");
    if (!gid)
        return std::unexpected(std::move(gid.error()));
    if (*gid)
        return ObjectKind::Tile;
    auto ellipse = tmx.contains("ellipse");
    if (!ellipse)
        return std::unexpected(std::move(ellipse.error()));
    if (*ellipse) {
        auto pos = read_position(tmx);
        if (!pos)
            return std::unexpected(std::move(pos.error()));
        return std::unexpected(tmx_object_error(*pos, "object has unsupported ellipse shape"));
    }
    auto polygon = tmx.contains("polygon");
    if (!polygon)
        return std::unexpected(std::move(polygon.error()));
    if (*polygon) {
        auto pos = read_position(tmx);
        if (!pos)
            return std::unexpected(std::move(pos.error()));
        return std::unexpected(tmx_object_error(*pos, "object has unsupported polygon shape"));
    }
    auto polyline = tmx.contains("polyline");
    if (!polyline)
        return std::unexpected(std::move(polyline.error()));
    return *polyline ? ObjectKind::Polyline : ObjectKind::Rectangle;
}

std::expected<std::optional<TmxObject::TileObjectInfo>, StarException>
TmxObject::get_tile_object_info(Json const& tmx, TmxTilesets const& tilesets, TileLayer layer) {
    auto gid_value = tmx.opt_uint("gid");
    if (!gid_value)
        return std::unexpected(std::move(gid_value.error()));
    if (!*gid_value)
        return std::optional<TileObjectInfo>();
    if (!std::in_range<std::uint32_t>(**gid_value))
        return std::unexpected(StarException("Invalid TMX object GID"));
    auto const encoded = static_cast<std::uint32_t>(**gid_value);
    auto const flip_bits = encoded & TileFlip::AllBits;
    auto const gid = encoded & ~TileFlip::AllBits;
    if (flip_bits & (TileFlip::Vertical | TileFlip::Diagonal)) {
        auto pos = read_position(tmx);
        if (!pos)
            return std::unexpected(std::move(pos.error()));
        return std::unexpected(tmx_object_error(*pos, "object contains vertical or diagonal flips, "
                                                      "which are not supported"));
    }
    auto tile = tilesets.get_tile(gid, layer);
    if (!tile)
        return std::unexpected(std::move(tile.error()));
    return TileObjectInfo{std::cref(tile->get().properties), flip_bits};
}

std::expected<TileLayer, StarException>
TmxObject::get_layer(std::optional<Json> const& group_properties,
                     std::optional<Json> const& object_properties) {
    for (auto properties_ref : {std::cref(object_properties), std::cref(group_properties)}) {
        auto const& properties = properties_ref.get();
        if (properties) {
            auto has_layer = properties->contains("layer");
            if (!has_layer)
                return std::unexpected(std::move(has_layer.error()));
            if (*has_layer) {
                auto layer = properties->get_string("layer");
                if (!layer)
                    return std::unexpected(std::move(layer.error()));
                if (!Tiled::layer_names)
                    return std::unexpected(Tiled::layer_names.error());
                auto value = Tiled::layer_names->get_left(*layer);
                if (!value)
                    return std::unexpected(std::move(value.error()));
                return value->get();
            }
        }
    }
    return TileLayer::Foreground;
}

std::expected<Vec2I, StarException> TmxObject::read_position(Json const& tmx) {
    auto x = tmx.get_int("x");
    if (!x)
        return std::unexpected(std::move(x.error()));
    auto y = tmx.get_int("y");
    if (!y)
        return std::unexpected(std::move(y.error()));
    WideTmxPosition const position{*x / static_cast<std::int64_t>(tile_pixels),
                                   *y / static_cast<std::int64_t>(tile_pixels)};
    if (!tmx_position_fits(position))
        return std::unexpected(invalid_tmx_position());
    return Vec2I(position);
}

StarException TmxObject::tmx_object_error(Vec2I pos, String const& msg) {
    return StarException::format("At {},{}: {}", pos[0], pos[1], msg);
}

std::expected<TmxObjectGroup, StarException> TmxObjectGroup::create(Root& root, Json const& tmx,
                                                                    TmxTilesets const& tilesets) {
    TmxObjectGroup result;
    auto name = tmx.get_string("name");
    if (!name)
        return std::unexpected(std::move(name.error()));
    result.name_ = std::move(*name);
    auto group_properties = read_tmx_properties(tmx);
    if (!group_properties)
        return std::unexpected(std::move(group_properties.error()));
    auto objects_json = tmx.get("objects");
    if (!objects_json)
        return std::unexpected(std::move(objects_json.error()));
    auto objects = objects_json->array_ref();
    if (!objects)
        return std::unexpected(std::move(objects.error()));
    result.objects_.reserve(objects->get().size());
    for (Json const& definition : objects->get()) {
        auto object = TmxObject::create(root, *group_properties, definition, tilesets);
        if (!object)
            return std::unexpected(std::move(object.error()));
        result.objects_.push_back(std::move(*object));
    }
    return result;
}

std::expected<void, StarException> TmxPartReader::read_asset(String const& asset) {
    auto assets = root_.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto json = (*assets)->json(asset);
    if (!json)
        return std::unexpected(std::move(json.error()));
    auto map = TmxMap::create(root_, *json);
    if (!map)
        return std::unexpected(std::move(map.error()));
    maps_.push_back(std::move(*map));
    return {};
}

Vec2U TmxPartReader::size() const {
    if (maps_.empty())
        return {};
    auto const& last = maps_.back();
    return {last.width(), last.height()};
}

std::expected<void, StarException>
TmxPartReader::for_each_tile(TileCallback const& callback) const {
    for (auto const& map : maps_) {
        auto result = map.for_each_tile(callback);
        if (!result)
            return std::unexpected(std::move(result.error()));
        if (*result)
            break;
    }
    return {};
}

std::expected<void, StarException>
TmxPartReader::for_each_tile_at(Vec2I pos, TileCallback const& callback) const {
    for (auto const& map : maps_) {
        auto result = map.for_each_tile_at(pos, callback);
        if (!result)
            return std::unexpected(std::move(result.error()));
        if (*result)
            break;
    }
    return {};
}

}  // namespace Star::Dungeon
