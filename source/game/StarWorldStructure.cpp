import star.json;
import star.json_codec;
import star.json_extra;
import star.list;
import star.bi_map;
import star.rect;
import star.hash;
import star.asset_path;
import star.vector;
import star.game_types;
import star.material_types;
import std;
import star.string;
import star.map;
import star.format;
import star.image;
import star.color;

import star.assets;

import star.root;

import star.world_structure;
import star.material_database;
import star.image_metadata_database;

import star.algorithm;
namespace Star {

namespace {

template <typename T>
std::expected<T, StarException> read_material_field(Json const& object, String const& field,
                                                    T fallback) {
    auto value = object.find(field);
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (!*value || (*value)->get().is_null())
        return fallback;
    return checked_material_value<T>((*value)->get(), field.utf8());
}

std::expected<Color, StarException> block_key_color(Json const& value) {
    if (value.type() != Json::Type::Array)
        return value.as<Color>();
    auto channels = value.array_ref();
    if (!channels)
        return std::unexpected(std::move(channels.error()));
    auto const& components = channels->get();
    auto size = components.size();
    if (size != 3 && size != 4)
        return std::unexpected(JsonException("Json not an array of size 3 or 4 in jsonToColor"));
    Vec4B rgba(0, 0, 0, 255);
    for (std::size_t i = 0; i < size; ++i) {
        auto channel = checked_material_value<std::uint8_t>(components[i], "blockKey.value");
        if (!channel)
            return std::unexpected(std::move(channel.error()));
        rgba[i] = *channel;
    }
    return Color::rgba(rgba);
}

std::expected<Json, StarException> read_object_or_empty(Json const& object, String const& field) {
    auto value = object.find(field);
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (!*value || (*value)->get().is_null())
        return JsonObject{};
    auto const& entry = (*value)->get();
    if (auto members = entry.object_ref(); !members)
        return std::unexpected(std::move(members.error()));
    return entry;
}

struct BlockKey {
    struct Layer {
        MaterialId materialId;
        ModId modId;
        MaterialColorVariant color;
        MaterialHue hue;
        bool enabled;
        bool residual;

        WorldStructure::Block at(Vec2I position) const {
            return {.position = position,
                    .materialId = materialId,
                    .residual = residual,
                    .materialColor = color,
                    .materialHue = hue,
                    .materialMod = modId};
        }
    };

    Layer foreground;
    Layer background;
    WorldStructure::Object object;
    StringList flags;
    bool anchor;
};

std::expected<std::pair<Vec4B, BlockKey>, StarException>
read_block_key(Json const& config, MaterialDatabase const& materials) {
    auto readId = [&](String const& field, auto fallback,
                      auto lookup) -> std::expected<decltype(fallback), StarException> {
        auto value = config.find(field);
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (!*value || (*value)->get().is_null())
            return fallback;
        auto name = (*value)->get().string_ref();
        if (!name)
            return std::unexpected(std::move(name.error()));
        if (name->get().empty())
            return fallback;
        return (materials.*lookup)(name->get());
    };
    auto foregroundMat =
        readId("foregroundMat", STRUCTURE_MATERIAL_ID, &MaterialDatabase::material_id);
    if (!foregroundMat)
        return std::unexpected(std::move(foregroundMat.error()));
    auto foregroundMod = readId("foregroundMod", NO_MOD_ID, &MaterialDatabase::mod_id);
    if (!foregroundMod)
        return std::unexpected(std::move(foregroundMod.error()));
    auto backgroundMat =
        readId("backgroundMat", STRUCTURE_MATERIAL_ID, &MaterialDatabase::material_id);
    if (!backgroundMat)
        return std::unexpected(std::move(backgroundMat.error()));
    auto backgroundMod = readId("backgroundMod", NO_MOD_ID, &MaterialDatabase::mod_id);
    if (!backgroundMod)
        return std::unexpected(std::move(backgroundMod.error()));

    auto anchor = config.get<bool>("anchor", false);
    if (!anchor)
        return std::unexpected(std::move(anchor.error()));
    auto foregroundBlock = config.get<bool>("foregroundBlock", false);
    if (!foregroundBlock)
        return std::unexpected(std::move(foregroundBlock.error()));
    auto foregroundResidual = config.get<bool>("foregroundResidual", false);
    if (!foregroundResidual)
        return std::unexpected(std::move(foregroundResidual.error()));
    auto backgroundBlock = config.get<bool>("backgroundBlock", false);
    if (!backgroundBlock)
        return std::unexpected(std::move(backgroundBlock.error()));
    auto backgroundResidual = config.get<bool>("backgroundResidual", false);
    if (!backgroundResidual)
        return std::unexpected(std::move(backgroundResidual.error()));
    auto objectName = config.get<String>("object", "");
    if (!objectName)
        return std::unexpected(std::move(objectName.error()));
    auto objectDirection =
        config.get<String>("objectDirection", "left").and_then([](String const& name) {
            return enum_value<DIRECTION_NAMES>(name);
        });
    if (!objectDirection)
        return std::unexpected(std::move(objectDirection.error()));
    auto objectParameters = read_object_or_empty(config, "objectParameters");
    if (!objectParameters)
        return std::unexpected(std::move(objectParameters.error()));
    auto objectResidual = config.get<bool>("objectResidual", false);
    if (!objectResidual)
        return std::unexpected(std::move(objectResidual.error()));
    auto encodedFlags = config.find("flags");
    if (!encodedFlags)
        return std::unexpected(std::move(encodedFlags.error()));
    StringList flags;
    if (*encodedFlags) {
        auto parsed = json_decode<StringList>((*encodedFlags)->get());
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        flags = std::move(*parsed);
    }
    auto foregroundColor =
        read_material_field(config, "foregroundMatColor", DEFAULT_MATERIAL_COLOR_VARIANT);
    if (!foregroundColor)
        return std::unexpected(std::move(foregroundColor.error()));
    auto backgroundColor =
        read_material_field(config, "backgroundMatColor", DEFAULT_MATERIAL_COLOR_VARIANT);
    if (!backgroundColor)
        return std::unexpected(std::move(backgroundColor.error()));
    auto foregroundHue = read_material_field(config, "foregroundMatHue", MaterialHue{0});
    if (!foregroundHue)
        return std::unexpected(std::move(foregroundHue.error()));
    auto backgroundHue = read_material_field(config, "backgroundMatHue", MaterialHue{0});
    if (!backgroundHue)
        return std::unexpected(std::move(backgroundHue.error()));

    auto color = config.get("value").and_then(block_key_color);
    if (!color)
        return std::unexpected(std::move(color.error()));
    return std::pair{color->to_rgba(),
                     BlockKey{.foreground = {.materialId = *foregroundMat,
                                             .modId = *foregroundMod,
                                             .color = *foregroundColor,
                                             .hue = *foregroundHue,
                                             .enabled = *foregroundBlock,
                                             .residual = *foregroundResidual},
                              .background = {.materialId = *backgroundMat,
                                             .modId = *backgroundMod,
                                             .color = *backgroundColor,
                                             .hue = *backgroundHue,
                                             .enabled = *backgroundBlock,
                                             .residual = *backgroundResidual},
                              .object = {.position = {},
                                         .name = std::move(*objectName),
                                         .direction = *objectDirection,
                                         .parameters = std::move(*objectParameters),
                                         .residual = *objectResidual},
                              .flags = std::move(flags),
                              .anchor = *anchor}};
}

}  // namespace

WorldStructure::WorldStructure() = default;

std::expected<WorldStructure, StarException> WorldStructure::create(Root& root,
                                                                    String const& configPath) {
    WorldStructure result;
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto imageMetadata = root.content().get<ImageMetadataDatabase>();
    if (!imageMetadata)
        return std::unexpected(std::move(imageMetadata.error()));
    auto settings = (*assets)->json(configPath);
    if (!settings)
        return std::unexpected(std::move(settings.error()));
    result.region_ = RectI::null();
    auto storedConfig = read_object_or_empty(*settings, "config");
    if (!storedConfig)
        return std::unexpected(std::move(storedConfig.error()));
    result.config_ = std::move(*storedConfig);

    auto readOverlay = [&](Json const& overlay) -> std::expected<Overlay, StarException> {
        auto position = overlay.get<Vec2F>("position");
        if (!position)
            return std::unexpected(std::move(position.error()));
        auto imageName = overlay.get<String>("image");
        if (!imageName)
            return std::unexpected(std::move(imageName.error()));
        auto image = AssetPath::relative_to(configPath, *imageName);
        auto fullbright = overlay.get<bool>("fullbright", false);
        if (!fullbright)
            return std::unexpected(std::move(fullbright.error()));
        auto size = (*imageMetadata)->image_size(image);
        if (!size)
            return std::unexpected(std::move(size.error()));
        result.region_.combine(
            RectI::with_size(Vec2I::floor(*position), Vec2I::ceil(Vec2F(*size) / TILE_PIXELS)));
        return Overlay{.min = *position, .image = std::move(image), .fullbright = *fullbright};
    };
    auto readOverlays = [&](String const& field) -> std::expected<List<Overlay>, StarException> {
        auto value = settings->find(field);
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (!*value || (*value)->get().is_null())
            return List<Overlay>{};
        return json_to_list<Overlay>((*value)->get(), readOverlay);
    };
    auto backgroundOverlays = readOverlays("backgroundOverlays");
    if (!backgroundOverlays)
        return std::unexpected(std::move(backgroundOverlays.error()));
    result.backgroundOverlays_ = std::move(*backgroundOverlays);
    auto foregroundOverlays = readOverlays("foregroundOverlays");
    if (!foregroundOverlays)
        return std::unexpected(std::move(foregroundOverlays.error()));
    result.foregroundOverlays_ = std::move(*foregroundOverlays);

    Vec2I blockPosition{};
    auto encodedPosition = settings->find("blocksPosition");
    if (!encodedPosition)
        return std::unexpected(std::move(encodedPosition.error()));
    if (*encodedPosition && !(*encodedPosition)->get().is_null()) {
        auto const& value = (*encodedPosition)->get();
        if (auto array = value.array_ref(); !array)
            return std::unexpected(std::move(array.error()));
        auto position = value.as<Vec2I>();
        if (!position)
            return std::unexpected(std::move(position.error()));
        blockPosition = *position;
    }

    auto materials = root.content().get<MaterialDatabase>();
    if (!materials)
        return std::unexpected(std::move(materials.error()));
    HashMap<Vec4B, BlockKey> blockKeys;
    auto encodedKeys = settings->find("blockKey");
    if (!encodedKeys)
        return std::unexpected(std::move(encodedKeys.error()));
    if (*encodedKeys) {
        auto keys = (*assets)->fetch_json((*encodedKeys)->get(), configPath);
        if (!keys)
            return std::unexpected(std::move(keys.error()));
        auto entries = keys->array_ref();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        for (auto const& entry : entries->get()) {
            auto key = read_block_key(entry, **materials);
            if (!key)
                return std::unexpected(std::move(key.error()));
            blockKeys.insert_or_assign(key->first, std::move(key->second));
        }
    }
    std::optional<Vec2I> anchorPosition;
    auto hasBlockImage = settings->contains("blockImage");
    if (!hasBlockImage)
        return std::unexpected(std::move(hasBlockImage.error()));
    if (*hasBlockImage) {
        auto blockImageName = settings->get<String>("blockImage");
        if (!blockImageName)
            return std::unexpected(std::move(blockImageName.error()));
        auto image = (*assets)->image(AssetPath::relative_to(configPath, *blockImageName));
        if (!image)
            return std::unexpected(std::move(image.error()));
        auto const& blocksImage = **image;
        auto width = blocksImage.width();
        auto height = blocksImage.height();
        if (width != 0 && height != 0) {
            // Unmatched pixels also count; the maximum is the last pixel, not one past it.
            auto lastX = std::int64_t{blockPosition.x()} + width - 1;
            auto lastY = std::int64_t{blockPosition.y()} + height - 1;
            if (!std::in_range<int>(lastX) || !std::in_range<int>(lastY))
                return std::unexpected(
                    WorldStructureException("blockImage exceeds tile coordinate range"));
            result.region_.combine(
                RectI(blockPosition, Vec2I(static_cast<int>(lastX), static_cast<int>(lastY))));
        }

        for (unsigned y = 0; y < height; ++y) {
            for (unsigned x = 0; x < width; ++x) {
                auto pixel = blocksImage.get_rgb(x, y);
                if (!pixel)
                    return std::unexpected(std::move(pixel.error()));
                auto key = std::as_const(blockKeys).find_ref(*pixel);
                if (!key)
                    continue;
                auto const& blockKey = key->get();
                auto pos = Vec2I(static_cast<int>(std::int64_t{blockPosition.x()} + x),
                                 static_cast<int>(std::int64_t{blockPosition.y()} + y));

                if (blockKey.anchor) {
                    if (anchorPosition)
                        return std::unexpected(WorldStructureException(
                            Star::format("Multiple anchor points defined in blockImage, first "
                                         "point is at {}, second at {}",
                                         *anchorPosition, pos)));
                    anchorPosition = pos;
                }

                if (blockKey.foreground.enabled)
                    result.foregroundBlocks_.push_back(blockKey.foreground.at(pos));
                if (blockKey.background.enabled)
                    result.backgroundBlocks_.push_back(blockKey.background.at(pos));
                if (!blockKey.object.name.empty())
                    result.objects_.emplace_back(blockKey.object).position = pos;
                for (auto const& flag : blockKey.flags)
                    result.flaggedBlocks_[flag].push_back(pos);
            }
        }

        if (anchorPosition)
            result.anchorPosition_ = *anchorPosition;
        else
            result.anchorPosition_ = result.region_.center();

        // Objects put into the list are from top to bottom, need to place them
        // from bottom to top for objects on top of other objects.
        std::reverse(result.objects_.begin(), result.objects_.end());
    }
    return result;
}

std::expected<WorldStructure, StarException> WorldStructure::create(Json const& store) {
    WorldStructure result;
    auto overlayFromJson = [](Json const& value) -> std::expected<Overlay, StarException> {
        auto position = value.get<Vec2F>("min");
        if (!position)
            return std::unexpected(std::move(position.error()));
        auto image = value.get<String>("image");
        if (!image)
            return std::unexpected(std::move(image.error()));
        auto fullbright = value.get<bool>("fullbright");
        if (!fullbright)
            return std::unexpected(std::move(fullbright.error()));
        return Overlay{.min = *position, .image = std::move(*image), .fullbright = *fullbright};
    };
    auto blockFromJson = [](Json const& value) -> std::expected<Block, StarException> {
        auto position = value.get<Vec2I>("position");
        if (!position)
            return std::unexpected(std::move(position.error()));
        auto materialId = value.get("materialId").and_then([](Json const& id) {
            return checked_material_value<MaterialId>(id, "materialId");
        });
        if (!materialId)
            return std::unexpected(std::move(materialId.error()));
        auto residual = value.get<bool>("residual");
        if (!residual)
            return std::unexpected(std::move(residual.error()));
        auto materialColor =
            read_material_field(value, "materialColor", DEFAULT_MATERIAL_COLOR_VARIANT);
        if (!materialColor)
            return std::unexpected(std::move(materialColor.error()));
        auto materialHue = read_material_field(value, "materialHue", MaterialHue{0});
        if (!materialHue)
            return std::unexpected(std::move(materialHue.error()));
        auto materialMod = read_material_field(value, "modId", NO_MOD_ID);
        if (!materialMod)
            return std::unexpected(std::move(materialMod.error()));
        return Block{.position = *position,
                     .materialId = *materialId,
                     .residual = *residual,
                     .materialColor = *materialColor,
                     .materialHue = *materialHue,
                     .materialMod = *materialMod};
    };
    auto objectFromJson = [](Json const& value) -> std::expected<Object, StarException> {
        auto position = value.get<Vec2I>("position");
        if (!position)
            return std::unexpected(std::move(position.error()));
        auto name = value.get<String>("name");
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto direction = value.get<String>("direction").and_then([](String const& name) {
            return enum_value<DIRECTION_NAMES>(name);
        });
        if (!direction)
            return std::unexpected(std::move(direction.error()));
        auto parameters = value.get("parameters", {});
        if (!parameters)
            return std::unexpected(std::move(parameters.error()));
        auto residual = value.get<bool>("residual", false);
        if (!residual)
            return std::unexpected(std::move(residual.error()));
        return Object{.position = *position,
                      .name = std::move(*name),
                      .direction = *direction,
                      .parameters = std::move(*parameters),
                      .residual = *residual};
    };
    auto readList = [&store]<typename T>(String const& field, List<T>& destination,
                                         auto const& parse) -> std::expected<void, StarException> {
        auto value = store.get(field);
        if (!value)
            return std::unexpected(std::move(value.error()));
        auto items = json_to_list<T>(*value, parse);
        if (!items)
            return std::unexpected(std::move(items.error()));
        destination = std::move(*items);
        return {};
    };
    auto region = store.get<RectI>("region");
    if (!region)
        return std::unexpected(std::move(region.error()));
    result.region_ = *region;
    auto anchor = store.get<Vec2I>("anchorPosition");
    if (!anchor)
        return std::unexpected(std::move(anchor.error()));
    result.anchorPosition_ = *anchor;
    auto config = store.get("config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    result.config_ = std::move(*config);
    if (auto read = readList("backgroundOverlays", result.backgroundOverlays_, overlayFromJson);
        !read)
        return std::unexpected(std::move(read.error()));
    if (auto read = readList("foregroundOverlays", result.foregroundOverlays_, overlayFromJson);
        !read)
        return std::unexpected(std::move(read.error()));
    if (auto read = readList("backgroundBlocks", result.backgroundBlocks_, blockFromJson); !read)
        return std::unexpected(std::move(read.error()));
    if (auto read = readList("foregroundBlocks", result.foregroundBlocks_, blockFromJson); !read)
        return std::unexpected(std::move(read.error()));
    if (auto read = readList("objects", result.objects_, objectFromJson); !read)
        return std::unexpected(std::move(read.error()));
    auto flaggedBlocks = store.get("flaggedBlocks").and_then(&Json::iterate_object);
    if (!flaggedBlocks)
        return std::unexpected(std::move(flaggedBlocks.error()));
    for (auto const& [flag, value] : *flaggedBlocks) {
        auto blocks = value.as<List<Vec2I>>();
        if (!blocks)
            return std::unexpected(std::move(blocks.error()));
        result.flaggedBlocks_.insert_or_assign(flag, std::move(*blocks));
    }
    return result;
}

std::expected<Json, StarException> WorldStructure::config_value(String const& name) const {
    return config_.get(name, Json());
}

auto WorldStructure::background_overlays() const -> List<Overlay> const& {
    return backgroundOverlays_;
}

auto WorldStructure::foreground_overlays() const -> List<Overlay> const& {
    return foregroundOverlays_;
}

auto WorldStructure::background_blocks() const -> List<Block> const& {
    return backgroundBlocks_;
}

auto WorldStructure::foreground_blocks() const -> List<Block> const& {
    return foregroundBlocks_;
}

auto WorldStructure::objects() const -> List<Object> const& {
    return objects_;
}

auto WorldStructure::flagged_blocks(String const& flag) const& -> List<Vec2I> const& {
    static List<Vec2I> const empty;
    if (auto blocks = flaggedBlocks_.find_ref(flag))
        return blocks->get();
    return empty;
}

RectI WorldStructure::region() const {
    return region_;
}

Vec2I WorldStructure::anchor_position() const {
    return anchorPosition_;
}

void WorldStructure::set_anchor_position(Vec2I const& anchorPosition) {
    translate(anchorPosition - anchorPosition_);
}

void WorldStructure::translate(Vec2I const& distance) {
    if (!region_.is_null())
        region_.translate(distance);

    anchorPosition_ += distance;

    for (auto& bg : backgroundOverlays_)
        bg.min += Vec2F(distance);

    for (auto& fg : foregroundOverlays_)
        fg.min += Vec2F(distance);

    for (auto& b : backgroundBlocks_)
        b.position += distance;

    for (auto& b : foregroundBlocks_)
        b.position += distance;

    for (auto& object : objects_)
        object.position += distance;

    for (auto&& flagPair : flaggedBlocks_) {
        for (auto& pos : flagPair.second)
            pos += distance;
    }
}

std::expected<Json, StarException> WorldStructure::store() const {
    auto overlayToJson = [](Overlay const& o) -> Json {
        return JsonObject{{"min", json_from_vec2f(o.min)},
                          {"image", o.image},
                          {"fullbright", o.fullbright}};
    };

    auto blockToJson = [](Block const& b) -> Json {
        return JsonObject{{"position", json_from_vec2i(b.position)},
                          {"materialId", b.materialId},
                          {"residual", b.residual},
                          {"materialColor", b.materialColor},
                          {"materialHue", b.materialHue},
                          {"modId", b.materialMod}

        };
    };

    auto objectToJson = [](Object const& o) -> std::expected<Json, StarException> {
        auto direction = enum_name<DIRECTION_NAMES>(o.direction);
        if (!direction)
            return std::unexpected(std::move(direction.error()));
        return JsonObject{
            {"position", json_from_vec2i(o.position)},
            {"name", o.name},
            {"direction", String(*direction)},
            {"parameters", o.parameters},
            {"residual", o.residual},
        };
    };

    JsonArray objects;
    for (auto const& object : objects_) {
        auto stored = objectToJson(object);
        if (!stored)
            return stored;
        objects.push_back(std::move(*stored));
    }
    return JsonObject{{"region", json_from_recti(region_)},
                      {"anchorPosition", json_from_vec2i(anchorPosition_)},
                      {"config", config_},
                      {"backgroundOverlays", backgroundOverlays_.transformed(overlayToJson)},
                      {"foregroundOverlays", foregroundOverlays_.transformed(overlayToJson)},
                      {"backgroundBlocks", backgroundBlocks_.transformed(blockToJson)},
                      {"foregroundBlocks", foregroundBlocks_.transformed(blockToJson)},
                      {"objects", std::move(objects)},
                      {"flaggedBlocks",
                       transform<JsonObject>(flaggedBlocks_, [](std::pair<String,
                                                                          List<Vec2I>> const& p) {
                           return std::pair<String, Json>(p.first,
                                                          p.second.transformed(json_from_vec2i));
                       })}};
}

}  // namespace Star
