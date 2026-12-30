module;
import star.memory;
import star.json;
import star.json_extra;
import star.byte_array;
import star.data_stream_devices;

using ZstdCCtx = struct ZSTD_CCtx_s;
using ZstdDCtx = struct ZSTD_DCtx_s;
using ZstdDStream = ZstdDCtx;
using ZstdCStream = ZstdCCtx;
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
import star.generation_profile;
import star.tileset_database;
import star.compression;
import star.object_database;

namespace Star::dungeon {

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
        auto name = entry.get<String>("name");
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
            return result;
        if (*result)
            return true;
    }
    for (auto const& group : object_groups()) {
        auto result = group.for_each_tile(*this, callback);
        if (!result)
            return result;
        if (*result)
            return true;
    }
    return false;
}

std::expected<bool, StarException> TmxTileLayer::for_each_tile(TmxMap const& map,
                                                               TileCallback const& callback) const {
    auto const rowOrigin = static_cast<std::int64_t>(map.height()) - 1;
    if (!std::in_range<int>(rowOrigin - rect_.y_min()) ||
        !std::in_range<int>(rowOrigin - rect_.y_max()))
        return std::unexpected(invalid_tmx_position());
    auto const& tilesets = map.tilesets();
    auto visit = [&](auto const& data) -> std::expected<bool, StarException> {
        auto gid = data.begin();
        for (std::int64_t y = rect_.y_min(); y <= rect_.y_max(); ++y) {
            auto const localY = static_cast<int>(rowOrigin - y);
            for (std::int64_t x = rect_.x_min(); x <= rect_.x_max(); ++x) {
                auto tile = tilesets.get_tile(*gid++, layer_);
                if (!tile)
                    return std::unexpected(std::move(tile.error()));
                if (!callback)
                    return std::unexpected(DungeonException("Empty dungeon tile callback"));
                auto result = callback(Vec2I(static_cast<int>(x), localY), tile->get());
                if (!result || *result)
                    return result;
            }
        }
        return false;
    };
    return std::visit(visit, tileData_);
}

std::expected<bool, StarException>
TmxObjectGroup::for_each_tile(TmxMap const& map, TileCallback const& callback) const {
    for (auto const& object : objects()) {
        auto result = object.for_each_tile(map, callback);
        if (!result)
            return result;
        if (*result)
            return true;
    }
    return false;
}

std::expected<bool, StarException> TmxObject::for_each_tile(TmxMap const& map,
                                                            TileCallback const& callback) const {
    return visit_tiles_(map, {}, callback);
}

std::expected<bool, StarException> TmxObject::visit_tiles_(TmxMap const& map,
                                                           std::optional<Vec2I> query,
                                                           TileCallback const& callback) const {
    auto emit = [&](Vec2I position) -> std::expected<bool, StarException> {
        if (query && *query != position)
            return false;
        if (!callback)
            return std::unexpected(DungeonException("Empty dungeon tile callback"));
        return callback(position, tile());
    };
    auto emitOffset = [&](WideTmxPosition position) -> std::expected<bool, StarException> {
        if (!tmx_position_fits(position))
            return std::unexpected(invalid_tmx_position());
        return emit(Vec2I(position));
    };
    auto const height = static_cast<std::int64_t>(map.height());
    if (kind_ == ObjectKind::Stagehand) {
        auto const xSum = static_cast<std::int64_t>(rect_.x_min()) + rect_.x_max();
        auto const ySum = static_cast<std::int64_t>(rect_.y_min()) + rect_.y_max();
        // X truncates toward zero, but Tiled's bottom-anchored Y rounds up.
        auto const centerY = ySum / 2 + (ySum % 2 > 0);
        return emitOffset({xSum / 2, height - centerY});
    }
    if (kind_ == ObjectKind::Tile)
        return emitOffset({pos().x(), height - pos().y()});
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
        auto const rowOrigin = height - 1;
        if (!std::in_range<int>(rowOrigin - rect_.y_min()) ||
            !std::in_range<int>(rowOrigin - (rect_.y_max() - 1)))
            return std::unexpected(invalid_tmx_position());
        for (int x = rect_.min().x(); x < rect_.max().x(); ++x) {
            for (int y = rect_.min().y(); y < rect_.max().y(); ++y) {
                auto result = emit(Vec2I(x, rowOrigin - y));
                if (!result)
                    return result;
                if (*result)
                    return true;
            }
        }
        return false;
    }
    if constexpr (Star::DEBUG_ENABLED)
        Star::star_assert_failed((kind_ == ObjectKind::Polyline));
    for (Vec2I point : polyline_) {
        auto result = emitOffset({static_cast<std::int64_t>(rect_.x_min()) + point.x(),
                                  height - 1 - rect_.y_min() - point.y()});
        if (!result)
            return result;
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
            return result;
        if (*result)
            return true;
    }
    for (auto const& group : object_groups()) {
        auto result = group.for_each_tile_at(pos, *this, callback);
        if (!result)
            return result;
        if (*result)
            return true;
    }
    return false;
}

std::expected<bool, StarException>
TmxTileLayer::for_each_tile_at(Vec2I pos, TmxMap const& map, TileCallback const& callback) const {
    auto const y = static_cast<std::int64_t>(map.height()) - 1 - pos.y();
    auto index = tile_index_(pos.x(), y);
    if (!index)
        return false;
    auto tile = map.tilesets().get_tile(gid_at_(*index), layer_);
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
            return result;
        if (*result)
            return true;
    }
    return false;
}

std::expected<bool, StarException> TmxObject::for_each_tile_at(Vec2I pos, TmxMap const& map,
                                                               TileCallback const& callback) const {
    return visit_tiles_(map, pos, callback);
}

std::expected<TmxTileLayer, StarException> TmxTileLayer::create(Json const& layer) {
    TmxTileLayer result;
    auto width = layer.get<std::int64_t>("width");
    if (!width)
        return std::unexpected(std::move(width.error()));
    auto height = layer.get<std::int64_t>("height");
    if (!height)
        return std::unexpected(std::move(height.error()));
    auto x = layer.get<std::int64_t>("x", 0);
    if (!x)
        return std::unexpected(std::move(x.error()));
    auto y = layer.get<std::int64_t>("y", 0);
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
    auto byteCount = static_cast<std::size_t>(area) * sizeof(std::uint32_t);
    result.rect_ =
        RectI(Vec2I(static_cast<int>(*x), static_cast<int>(*y)),
              Vec2I(static_cast<int>(*x + *width - 1), static_cast<int>(*y + *height - 1)));
    auto name = layer.get<String>("name");
    if (!name)
        return std::unexpected(std::move(name.error()));
    result.name_ = std::move(*name);
    auto tileLayer = enum_value<tiled::LAYER_NAMES>(result.name_);
    if (!tileLayer)
        return std::unexpected(std::move(tileLayer.error()));
    result.layer_ = *tileLayer;
    auto compressed = layer.contains("compression");
    if (!compressed)
        return std::unexpected(std::move(compressed.error()));
    // Decode once, widening only the prefix already consumed. Keep every GID,
    // including holes and out-of-range values: only a visit validates a lookup.
    auto append = [&](std::uint32_t encoded) {
        auto const gid = encoded & ~TileFlip::AllBits;
        auto insert = [gid, area](auto& values) {
            using Gid = std::remove_reference_t<decltype(values)>::value_type;
            if (!std::in_range<Gid>(gid))
                return false;
            if (values.empty())
                values.reserve(area);
            values.push_back(static_cast<Gid>(gid));
            return true;
        };
        if (std::visit(insert, result.tileData_))
            return;
        auto widen = [&]<typename Gid>(std::vector<Gid> values) {
            values.reserve(area);
            std::visit([&](auto const&
                               old) { values.insert(values.end(), old.begin(), old.end()); },
                       result.tileData_);
            values.push_back(static_cast<Gid>(gid));
            result.tileData_ = std::move(values);
        };
        if (std::in_range<std::uint16_t>(gid))
            widen(std::vector<std::uint16_t>{});
        else
            widen(std::vector<std::uint32_t>{});
    };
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
        for (Json const& index : data->get()) {
            auto gid = index.as<std::uint64_t>();
            if (!gid)
                return std::unexpected(std::move(gid.error()));
            if (!std::in_range<std::uint32_t>(*gid))
                return std::unexpected(StarException("Invalid TMX layer GID"));
            append(static_cast<std::uint32_t>(*gid));
        }
    } else {
        auto compression = layer.get<String>("compression");
        if (!compression)
            return std::unexpected(std::move(compression.error()));
        auto json = layer.get("data");
        if (!json)
            return std::unexpected(std::move(json.error()));
        auto data = json->string_ref();
        if (!data)
            return std::unexpected(std::move(data.error()));
        auto base64Data = base64_decode(data->get().utf8());
        ByteArray bytes;
        if (*compression == "") {
            bytes = std::move(base64Data);
        } else {
            auto decoded = [&]() -> std::expected<ByteArray, StarException> {
                auto limit = std::min(byteCount, MAX_UNCOMPRESSED_SIZE);
                if (*compression == "gzip")
                    return decompress_gzip(base64Data, limit);
                if (*compression == "zlib")
                    return decompress(base64Data, limit);
                if (*compression == "zstd")
                    return ZstdCompression::decompress(base64Data, limit);
                return std::unexpected(
                    StarException::format("TMXTileLayer does not support compression mode {}",
                                          *compression));
            }();
            if (!decoded)
                return std::unexpected(std::move(decoded.error()));
            bytes = std::move(*decoded);
        }
        if (bytes.size() != byteCount)
            return std::unexpected(
                StarException("TMX tile layer byte count does not match its dimensions"));
        auto const payload = std::as_bytes(std::as_const(bytes).span());
        for (std::size_t i = 0; i < byteCount; i += sizeof(std::uint32_t)) {
            auto const gid = std::to_integer<std::uint32_t>(payload[i]) |
                             (std::to_integer<std::uint32_t>(payload[i + 1]) << 8) |
                             (std::to_integer<std::uint32_t>(payload[i + 2]) << 16) |
                             (std::to_integer<std::uint32_t>(payload[i + 3]) << 24);
            append(gid);
        }
    }
    if (generation::gDetails) {
        generation::gDetails->denseGids += area;
        generation::gDetails->layerBytes +=
            std::visit([](auto const& values) { return values.size() * sizeof(values.front()); },
                       result.tileData_);
    }
    return result;
}

std::shared_ptr<TmxTilesets const> TmxTilesets::Cache::find_(Sources const& sources) {
    std::lock_guard lock(mutex_);
    auto found = layouts_.find(sources);
    if (found == layouts_.end())
        return {};
    found->second.use = ++clock_;
    return found->second.layout;
}

std::shared_ptr<TmxTilesets const>
TmxTilesets::Cache::publish_(Sources sources, std::shared_ptr<TmxTilesets const> layout) {
    // Release the evicted sources and any losing build after unlocking.
    decltype(layouts_)::node_type evicted;
    std::lock_guard lock(mutex_);
    auto [it, inserted] = layouts_.try_emplace(std::move(sources), std::move(layout), ++clock_);
    if (!inserted)
        it->second.use = clock_;
    if (layouts_.size() > CAPACITY) {
        auto oldest = std::ranges::min_element(layouts_, {},
                                               [](auto const& entry) { return entry.second.use; });
        evicted = layouts_.extract(oldest);
    }
    return it->second.layout;
}

std::expected<TmxMap, StarException>
TmxMap::create(Root& root, Json const& tmx, std::shared_ptr<TmxTilesets::Cache> const& cache) {
    generation::DetailScope timer(generation::Detail::Tmx);
    auto tileHeight = tmx.get<std::uint64_t>("tileheight");
    if (!tileHeight)
        return std::unexpected(std::move(tileHeight.error()));
    if (*tileHeight != 8)
        return std::unexpected(StarException("Invalid tile size"));
    auto tileWidth = tmx.get<std::uint64_t>("tilewidth");
    if (!tileWidth)
        return std::unexpected(std::move(tileWidth.error()));
    if (*tileWidth != 8)
        return std::unexpected(StarException("Invalid tile size"));
    auto width = tmx.get<std::uint64_t>("width");
    if (!width)
        return std::unexpected(std::move(width.error()));
    if (!std::in_range<int>(*width))
        return std::unexpected(StarException("Invalid TMX map width"));
    auto height = tmx.get<std::uint64_t>("height");
    if (!height)
        return std::unexpected(std::move(height.error()));
    if (!std::in_range<int>(*height))
        return std::unexpected(StarException("Invalid TMX map height"));
    auto tilesetsJson = tmx.get("tilesets");
    if (!tilesetsJson)
        return std::unexpected(std::move(tilesetsJson.error()));
    // Resolve in author order even on a hit. TilesetDatabase owns a bounded
    // cache, and reloading an evicted tileset can consume stable spawn seeds.
    auto sources = TmxTilesets::resolve_(root, *tilesetsJson);
    if (!sources)
        return std::unexpected(std::move(sources.error()));
    std::shared_ptr<TmxTilesets const> tilesets;
    if (cache)
        tilesets = cache->find_(*sources);
    if (tilesets) {
        if (generation::gDetails)
            ++generation::gDetails->layoutHits;
    } else {
        auto indexed = TmxTilesets::index_(root, *sources);
        if (!indexed)
            return std::unexpected(std::move(indexed.error()));
        if (generation::gDetails)
            ++generation::gDetails->layoutBuilds;
        tilesets = std::make_shared<TmxTilesets const>(std::move(*indexed));
        if (cache)
            tilesets = cache->publish_(std::move(*sources), std::move(tilesets));
    }
    TmxMap result(std::move(tilesets), static_cast<unsigned>(*width),
                  static_cast<unsigned>(*height));
    auto layerValue = tmx.get("layers");
    if (!layerValue)
        return std::unexpected(std::move(layerValue.error()));
    auto layers = layerValue->array_ref();
    if (!layers)
        return std::unexpected(std::move(layers.error()));
    for (Json const& tmxLayer : layers->get()) {
        auto type = tmxLayer.get<String>("type");
        if (!type)
            return std::unexpected(std::move(type.error()));
        if (*type == "tilelayer") {
            auto layer = TmxTileLayer::create(tmxLayer);
            if (!layer)
                return std::unexpected(std::move(layer.error()));
            result.tileLayers_.push_back(std::move(*layer));
        } else if (*type == "objectgroup") {
            auto group = TmxObjectGroup::create(root, tmxLayer, result.tilesets());
            if (!group)
                return std::unexpected(std::move(group.error()));
            result.objectGroups_.push_back(std::move(*group));
        } else {
            return std::unexpected(StarException::format("Unknown layer type '{}'", *type));
        }
    }
    return result;
}

std::optional<std::size_t> TmxTileLayer::tile_index_(int x, std::int64_t y) const {
    if (x < rect_.x_min() || x > rect_.x_max() || y < rect_.y_min() || y > rect_.y_max())
        return std::nullopt;
    auto const dx = static_cast<std::size_t>(x - rect_.x_min());
    auto const dy = static_cast<std::size_t>(y - rect_.y_min());
    return dx + dy * width();
}

std::uint32_t TmxTileLayer::gid_at_(std::size_t index) const {
    return std::visit<std::uint32_t>([index](auto const& data) { return data[index]; }, tileData_);
}

std::expected<std::reference_wrapper<tiled::Tile const>, StarException>
TmxTileLayer::get_tile(TmxTilesets const& tilesets, Vec2I pos) const {
    auto index = tile_index_(pos.x(), pos.y());
    if (!index)
        return std::cref(tilesets.null_tile());
    return tilesets.get_tile(gid_at_(*index), layer_);
}

[[nodiscard]] static std::expected<String, StarException> tileset_asset_path(String relativePath) {
    // Tiled can reference another package via parent paths; retain the suffix
    // beginning at the last known /tilesets/ segment.
    StringView path(relativePath);
    auto i = path.rfind("/tilesets/", String::CaseInsensitive);
    if (!i)
        return std::unexpected(std::move(i.error()));
    if (*i != npos && *i != 0) {
        if (auto removed = relativePath.erase(0, *i); !removed)
            return std::unexpected(std::move(removed.error()));
    }
    return relativePath;
}

std::expected<TmxTilesets, StarException> TmxTilesets::create(Root& root, Json const& tmx) {
    auto sources = resolve_(root, tmx);
    if (!sources)
        return std::unexpected(std::move(sources.error()));
    return index_(root, *sources);
}

std::expected<TmxTilesets::Sources, StarException> TmxTilesets::resolve_(Root& root,
                                                                         Json const& tmx) {
    auto definitions = tmx.array_ref();
    if (!definitions)
        return std::unexpected(std::move(definitions.error()));
    Sources sources;
    sources.reserve(definitions->get().size());
    std::shared_ptr<TilesetDatabase const> database;
    for (Json const& definition : definitions->get()) {
        auto source = definition.find("source");
        if (!source)
            return std::unexpected(std::move(source.error()));
        if (!*source) {
            auto name = definition.opt<String>("name");
            if (!name)
                return std::unexpected(std::move(name.error()));
            return std::unexpected(StarException::format("Tiled map has embedded tileset {}",
                                                         Star::output_optional(*name)));
        }
        auto sourcePath = (*source)->get().string_ref();
        if (!sourcePath)
            return std::unexpected(std::move(sourcePath.error()));
        auto path = tileset_asset_path(sourcePath->get());
        if (!path)
            return std::unexpected(std::move(path.error()));
        if (!database) {
            auto loaded = root.content().get<TilesetDatabase>();
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            database = std::move(*loaded);
        }
        auto tileset = database->get(*path);
        if (!tileset)
            return std::unexpected(std::move(tileset.error()));
        auto firstGid = definition.get<std::uint64_t>("firstgid");
        if (!firstGid)
            return std::unexpected(std::move(firstGid.error()));
        constexpr std::uint32_t MAX_GID = ~TileFlip::AllBits;
        if (*firstGid > MAX_GID)
            return std::unexpected(StarException("TMX tileset firstgid is not representable"));
        auto const count = (*tileset)->size();
        if (count == 0)
            continue;
        auto const first = static_cast<std::uint32_t>(*firstGid);
        if (count - 1 > MAX_GID - first)
            return std::unexpected(StarException("TMX tileset GID endpoint is not representable"));
        sources.emplace_back(first, std::move(*tileset));
    }
    return sources;
}

std::expected<TmxTilesets, StarException> TmxTilesets::index_(Root& root, Sources const& sources) {
    TmxTilesets result;
    std::map<std::uint32_t, GidRange> ranges;
    result.tilesets_.reserve(sources.size());
    for (auto const& [first, tileset] : sources) {
        auto const last = first + static_cast<std::uint32_t>(tileset->size() - 1);
        auto const tilesetIndex = result.tilesets_.size();
        result.tilesets_.push_back(tileset);

        // Later definitions replace the entire range, including unpopulated tiles.
        auto next = ranges.lower_bound(first);
        if (next != ranges.begin()) {
            auto& previous = std::prev(next)->second;
            if (previous.lastGid >= first) {
                auto tail = previous;
                previous.lastGid = first - 1;
                if (tail.lastGid > last) {
                    tail.firstGid = last + 1;
                    next = ranges.emplace_hint(next, tail.firstGid, tail);
                }
            }
        }
        while (next != ranges.end() && next->first <= last) {
            auto tail = next->second;
            next = ranges.erase(next);
            if (tail.lastGid > last) {
                tail.firstGid = last + 1;
                next = ranges.emplace_hint(next, tail.firstGid, tail);
                break;
            }
        }
        ranges.emplace_hint(next, first, GidRange{first, last, first, tilesetIndex});
    }
    auto nullTile = tiled::Tile::create(root, tiled::Properties(), TileLayer::Foreground);
    if (!nullTile)
        return std::unexpected(std::move(nullTile.error()));
    result.nullTile_ = std::move(*nullTile);
    JsonObject emptyBackProperties;
    emptyBackProperties["clear"] = "true";
    auto emptyBackTile =
        tiled::Tile::create(root, tiled::Properties(emptyBackProperties), TileLayer::Background);
    if (!emptyBackTile)
        return std::unexpected(std::move(emptyBackTile.error()));
    result.emptyBackTile_ = std::move(*emptyBackTile);
    if (ranges.empty())
        return result;
    result.lastGid_ = ranges.rbegin()->second.lastGid;

    // Index the largest compact prefix directly without allocating slots for
    // distant sparse ranges. The remaining storage is proportional to ranges.
    auto sparse = ranges.begin();
    std::size_t sparseCount = ranges.size();
    std::size_t denseCount = 0;
    std::uint64_t covered = 0;
    std::size_t scanned = 0;
    for (auto it = ranges.begin(); it != ranges.end(); ++it) {
        auto const& range = it->second;
        auto const end = static_cast<std::uint64_t>(range.lastGid) + 1;
        covered += end - range.firstGid;
        ++scanned;
        if (end <= 2 * covered && end <= result.denseTiles_.max_size()) {
            sparse = std::next(it);
            sparseCount = ranges.size() - scanned;
            denseCount = static_cast<std::size_t>(end);
        }
    }
    auto const empty = GidTiles{std::cref(*result.nullTile_), std::cref(*result.emptyBackTile_)};
    result.denseTiles_.reserve(denseCount);
    for (auto it = ranges.begin(); it != sparse; ++it) {
        auto const& range = it->second;
        result.denseTiles_.resize(range.firstGid, empty);
        auto const& tileset = *result.tilesets_[range.tilesetIndex];
        auto const& foreground = tileset.tiles(TileLayer::Foreground);
        auto const& background = tileset.tiles(TileLayer::Background);
        for (auto gid = range.firstGid; gid <= range.lastGid; ++gid) {
            auto const index = gid - range.tilesetFirstGid;
            auto const& front = foreground[index];
            auto const& back = background[index];
            result.denseTiles_.push_back(GidTiles{front ? std::cref(*front) : empty.foreground,
                                                  back ? std::cref(*back) : empty.background});
        }
    }
    result.sparseRanges_.reserve(sparseCount);
    for (; sparse != ranges.end(); ++sparse)
        result.sparseRanges_.push_back(sparse->second);
    return result;
}

std::expected<std::reference_wrapper<tiled::Tile const>, StarException>
TmxTilesets::get_tile(std::uint32_t gid, TileLayer layer) const {
    auto const foreground = layer == TileLayer::Foreground;
    if (gid < denseTiles_.size()) {
        auto const& tiles = denseTiles_[gid];
        return foreground ? tiles.foreground : tiles.background;
    }
    if (!lastGid_ || gid > *lastGid_)
        return std::unexpected(OutOfRangeException(Star::format("out of range list::at({})", gid)));
    auto range = std::ranges::upper_bound(sparseRanges_, gid, {}, &GidRange::firstGid);
    if (range != sparseRanges_.begin()) {
        --range;
        if (gid <= range->lastGid) {
            auto const& tileset = *tilesets_[range->tilesetIndex];
            auto const& tiles =
                tileset.tiles(foreground ? TileLayer::Foreground : TileLayer::Background);
            auto const& tile = tiles[gid - range->tilesetFirstGid];
            if (tile)
                return std::cref(*tile);
        }
    }
    return std::cref(foreground ? *nullTile_ : *emptyBackTile_);
}

std::expected<TmxObject, StarException>
TmxObject::create(Root& root, std::optional<Json> const& groupProperties, Json const& tmx,
                  TmxTilesets const& tilesets) {
    TmxObject result;
    auto id = tmx.get<std::uint64_t>("id");
    if (!id)
        return std::unexpected(std::move(id.error()));
    auto objectProperties = read_tmx_properties(tmx);
    if (!objectProperties)
        return std::unexpected(std::move(objectProperties.error()));
    auto layer = get_layer_(groupProperties, *objectProperties);
    if (!layer)
        return std::unexpected(std::move(layer.error()));
    auto info = get_tile_object_info_(tmx, tilesets, *layer);
    if (!info)
        return std::unexpected(std::move(info.error()));
    // Start at the highest-priority nonempty source; add lower-priority defaults.
    auto properties = [&] {
        if (*objectProperties)
            return tiled::Properties(**objectProperties);
        if (*info)
            return (**info).tileProperties.get();
        if (groupProperties)
            return tiled::Properties(*groupProperties);
        return tiled::Properties();
    }();
    if (*objectProperties && *info)
        properties = properties.inherit((**info).tileProperties.get());
    if ((*objectProperties || *info) && groupProperties) {
        auto group = groupProperties->object_ref();
        if (group && !group->get().empty())
            properties = properties.inherit(*groupProperties);
    }
    bool flipX = *info && (((**info).flipBits & TileFlip::Horizontal) != 0);
    auto kind = get_object_kind_(tmx, *objectProperties);
    if (!kind)
        return std::unexpected(std::move(kind.error()));
    result.kind_ = *kind;
    auto pos = read_position_(tmx);
    if (!pos)
        return std::unexpected(std::move(pos.error()));
    auto imagePosition = read_image_position_(properties);
    if (!imagePosition)
        return std::unexpected(std::move(imagePosition.error()));
    auto size = read_size_(tmx);
    if (!size)
        return std::unexpected(std::move(size.error()));
    auto const rectMin = WideTmxPosition(*pos) - WideTmxPosition(*imagePosition);
    auto const rectMax = rectMin + WideTmxPosition(*size);
    if (!tmx_position_fits(rectMin) || !tmx_position_fits(rectMax))
        return std::unexpected(invalid_tmx_position());
    result.rect_ = RectI(Vec2I(rectMin), Vec2I(rectMax));
    JsonObject computedProperties;
    if (*kind == ObjectKind::Stagehand) {
        Vec2I center = result.rect_.center();
        auto area =
            json_from_recti(RectI(result.rect_.min() - center, result.rect_.max() - center)).repr();
        if (!area)
            return std::unexpected(std::move(area.error()));
        computedProperties["broadcastArea"] = std::move(*area);
    }
    auto rotation = tmx.opt<float>("rotation");
    if (!rotation)
        return std::unexpected(std::move(rotation.error()));
    if (*rotation && **rotation != 0.0f)
        return std::unexpected(
            tmx_object_error_(*pos, "object is rotated, which is not supported"));
    auto polyline = tmx.find("polyline");
    if (!polyline)
        return std::unexpected(std::move(polyline.error()));
    if (*polyline && !(*polyline)->get().is_null()) {
        auto points = (*polyline)->get().array_ref();
        if (!points)
            return std::unexpected(std::move(points.error()));
        result.polyline_.reserve(points->get().size());
        for (auto const& point : points->get()) {
            auto vertex = read_position_(point);
            if (!vertex)
                return std::unexpected(std::move(vertex.error()));
            result.polyline_.push_back(*vertex);
        }
        computedProperties["wire"] = "_polylineWire" + Star::to_string(*id);
        computedProperties["local"] = "true";
    }
    if (!computedProperties.empty())
        properties = properties.inherit(Json(std::move(computedProperties)));
    auto tile = tiled::Tile::create(root, properties, *layer, flipX);
    if (!tile)
        return std::unexpected(std::move(tile.error()));
    result.tile_ = std::move(*tile);
    return result;
}

std::expected<Vec2I, StarException> TmxObject::read_size_(Json const& tmx) {
    auto width = tmx.contains("width");
    if (!width)
        return std::unexpected(std::move(width.error()));
    if (*width) {
        auto height = tmx.contains("height");
        if (!height)
            return std::unexpected(std::move(height.error()));
        if (*height) {
            auto w = tmx.get<std::uint64_t>("width");
            if (!w)
                return std::unexpected(std::move(w.error()));
            auto h = tmx.get<std::uint64_t>("height");
            if (!h)
                return std::unexpected(std::move(h.error()));
            auto const x = *w / TILE_PIXELS;
            auto const y = *h / TILE_PIXELS;
            if (!std::in_range<int>(x) || !std::in_range<int>(y))
                return std::unexpected(invalid_tmx_position());
            return Vec2I(static_cast<int>(x), static_cast<int>(y));
        }
    }
    return Vec2I();
}

std::expected<Vec2I, StarException>
TmxObject::read_image_position_(tiled::Properties const& properties) {
    auto x = properties.opt<float>("imagePositionX");
    if (!x)
        return std::unexpected(std::move(x.error()));
    auto y = properties.opt<float>("imagePositionY");
    if (!y)
        return std::unexpected(std::move(y.error()));
    auto const dx = std::trunc(static_cast<double>(x->value_or(0)) / TILE_PIXELS);
    auto const dy = std::trunc(-static_cast<double>(y->value_or(0)) / TILE_PIXELS);
    constexpr double MIN = std::numeric_limits<int>::min(), MAX = std::numeric_limits<int>::max();
    if (!is_finite(dx) || !is_finite(dy) || dx < MIN || dx > MAX || dy < MIN || dy > MAX)
        return std::unexpected(invalid_tmx_position());
    return Vec2I(static_cast<int>(dx), static_cast<int>(dy));
}

std::expected<ObjectKind, StarException>
TmxObject::get_object_kind_(Json const& tmx, std::optional<Json> const& objectProperties) {
    if (objectProperties) {
        auto stagehand = objectProperties->contains("stagehand");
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
        auto pos = read_position_(tmx);
        if (!pos)
            return std::unexpected(std::move(pos.error()));
        return std::unexpected(tmx_object_error_(*pos, "object has unsupported ellipse shape"));
    }
    auto polygon = tmx.contains("polygon");
    if (!polygon)
        return std::unexpected(std::move(polygon.error()));
    if (*polygon) {
        auto pos = read_position_(tmx);
        if (!pos)
            return std::unexpected(std::move(pos.error()));
        return std::unexpected(tmx_object_error_(*pos, "object has unsupported polygon shape"));
    }
    auto polyline = tmx.contains("polyline");
    if (!polyline)
        return std::unexpected(std::move(polyline.error()));
    return *polyline ? ObjectKind::Polyline : ObjectKind::Rectangle;
}

std::expected<std::optional<TmxObject::TileObjectInfo>, StarException>
TmxObject::get_tile_object_info_(Json const& tmx, TmxTilesets const& tilesets, TileLayer layer) {
    auto gidValue = tmx.opt<std::uint64_t>("gid");
    if (!gidValue)
        return std::unexpected(std::move(gidValue.error()));
    if (!*gidValue)
        return std::optional<TileObjectInfo>();
    if (!std::in_range<std::uint32_t>(**gidValue))
        return std::unexpected(StarException("Invalid TMX object GID"));
    auto const encoded = static_cast<std::uint32_t>(**gidValue);
    auto const flipBits = encoded & TileFlip::AllBits;
    auto const gid = encoded & ~TileFlip::AllBits;
    if (flipBits & (TileFlip::Vertical | TileFlip::Diagonal)) {
        auto pos = read_position_(tmx);
        if (!pos)
            return std::unexpected(std::move(pos.error()));
        return std::unexpected(tmx_object_error_(*pos,
                                                 "object contains vertical or diagonal flips, "
                                                 "which are not supported"));
    }
    auto tile = tilesets.get_tile(gid, layer);
    if (!tile)
        return std::unexpected(std::move(tile.error()));
    return TileObjectInfo{std::cref(tile->get().properties), flipBits};
}

std::expected<TileLayer, StarException>
TmxObject::get_layer_(std::optional<Json> const& groupProperties,
                      std::optional<Json> const& objectProperties) {
    for (auto propertiesRef : {std::cref(objectProperties), std::cref(groupProperties)}) {
        auto const& properties = propertiesRef.get();
        if (!properties)
            continue;
        auto field = properties->find("layer");
        if (!field)
            return std::unexpected(std::move(field.error()));
        if (!*field)
            continue;
        auto layer = (*field)->get().string_ref();
        if (!layer)
            return std::unexpected(std::move(layer.error()));
        auto value = enum_value<tiled::LAYER_NAMES>(layer->get());
        if (!value)
            return value;
        return *value;
    }
    return TileLayer::Foreground;
}

std::expected<Vec2I, StarException> TmxObject::read_position_(Json const& tmx) {
    auto x = tmx.get<std::int64_t>("x");
    if (!x)
        return std::unexpected(std::move(x.error()));
    auto y = tmx.get<std::int64_t>("y");
    if (!y)
        return std::unexpected(std::move(y.error()));
    WideTmxPosition const position{*x / static_cast<std::int64_t>(TILE_PIXELS),
                                   *y / static_cast<std::int64_t>(TILE_PIXELS)};
    if (!tmx_position_fits(position))
        return std::unexpected(invalid_tmx_position());
    return Vec2I(position);
}

StarException TmxObject::tmx_object_error_(Vec2I pos, String const& msg) {
    return StarException::format("At {},{}: {}", pos[0], pos[1], msg);
}

std::expected<TmxObjectGroup, StarException> TmxObjectGroup::create(Root& root, Json const& tmx,
                                                                    TmxTilesets const& tilesets) {
    TmxObjectGroup result;
    auto name = tmx.get<String>("name");
    if (!name)
        return std::unexpected(std::move(name.error()));
    result.name_ = std::move(*name);
    auto groupProperties = read_tmx_properties(tmx);
    if (!groupProperties)
        return std::unexpected(std::move(groupProperties.error()));
    auto objectsJson = tmx.get("objects");
    if (!objectsJson)
        return std::unexpected(std::move(objectsJson.error()));
    auto objects = objectsJson->array_ref();
    if (!objects)
        return std::unexpected(std::move(objects.error()));
    result.objects_.reserve(objects->get().size());
    for (Json const& definition : objects->get()) {
        auto object = TmxObject::create(root, *groupProperties, definition, tilesets);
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
    auto json = [&] {
        generation::DetailScope timer(generation::Detail::DungeonJson);
        return (*assets)->json(asset);
    }();
    if (!json)
        return std::unexpected(std::move(json.error()));
    auto map = TmxMap::create(root_, *json, cache_.lock());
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

}  // namespace Star::dungeon
