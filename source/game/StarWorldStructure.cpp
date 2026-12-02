import star.json;
import star.json_extra;
import star.list;
import star.bi_map;
import star.data_stream;
import star.rect;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.vector;
import star.game_types;
import star.material_types;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.string;
import star.map;
import star.format;
import star.data_stream_extra;
import star.image;
import star.color;

import star.collision_block;
import star.item_descriptor;
import star.asset_source;
import star.assets;

import star.configuration;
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
        return json_to_color(value);
    auto channels = value.array_ptr();
    if (!channels)
        return std::unexpected(std::move(channels.error()));
    auto size = (*channels)->size();
    if (size != 3 && size != 4)
        return std::unexpected(JsonException("Json not an array of size 3 or 4 in jsonToColor"));
    Vec4B rgba(0, 0, 0, 255);
    for (std::size_t i = 0; i < size; ++i) {
        auto channel = checked_material_value<std::uint8_t>((**channels)[i], "blockKey.value");
        if (!channel)
            return std::unexpected(std::move(channel.error()));
        rgba[i] = *channel;
    }
    return Color::rgba(rgba);
}

}  // namespace

WorldStructure::WorldStructure() = default;

std::expected<WorldStructure, StarException> WorldStructure::create(Root& root,
                                                                    String const& configPath) {
    WorldStructure result;
    auto autoassetsResult1 = root.assets();
    if (!autoassetsResult1)
        return std::unexpected(std::move(autoassetsResult1.error()));
    auto assets = std::move((*autoassetsResult1));
    auto metadataResult = root.image_metadata_database();
    if (!metadataResult)
        return std::unexpected(std::move(metadataResult.error()));
    auto imageMetadata = std::move((*metadataResult));
    auto autosettingsResult1 = assets->json(configPath);
    if (!autosettingsResult1)
        return std::unexpected(std::move(autosettingsResult1.error()));
    auto settings = std::move((*autosettingsResult1));
    result.region_ = RectI::null();
    auto storedConfig = settings.get_object("config", JsonObject());
    if (!storedConfig)
        return std::unexpected(std::move(storedConfig.error()));
    result.config_ = std::move((*storedConfig));
    auto autobackgroundOverlaysResult1 = settings.get_array("backgroundOverlays", JsonArray());
    if (!autobackgroundOverlaysResult1)
        return std::unexpected(std::move(autobackgroundOverlaysResult1.error()));
    auto backgroundOverlays = std::move((*autobackgroundOverlaysResult1));
    for (auto const& overlaySettings : backgroundOverlays) {
        auto autopositionResult1 = overlaySettings.get("position");
        if (!autopositionResult1)
            return std::unexpected(std::move(autopositionResult1.error()));
        auto autopositionResult2 = json_to_vec2f((*autopositionResult1));
        if (!autopositionResult2)
            return std::unexpected(std::move(autopositionResult2.error()));
        auto position = std::move((*autopositionResult2));
        auto overlayImageName = overlaySettings.get_string("image");
        if (!overlayImageName)
            return std::unexpected(std::move(overlayImageName.error()));
        auto image = AssetPath::relative_to(configPath, (*overlayImageName));
        auto autofullbrightResult1 = overlaySettings.get_bool("fullbright", false);
        if (!autofullbrightResult1)
            return std::unexpected(std::move(autofullbrightResult1.error()));
        auto fullbright = std::move((*autofullbrightResult1));
        Overlay overlay{.min = position, .image = std::move(image), .fullbright = fullbright};
        result.backgroundOverlays_.push_back(overlay);
        auto sizeResult = imageMetadata->image_size(overlay.image);
        if (!sizeResult)
            return std::unexpected(std::move(sizeResult.error()));
        auto imageSize = std::move((*sizeResult));
        result.region_.combine(RectI::with_size(Vec2I::floor(overlay.min),
                                                Vec2I::ceil(Vec2F(imageSize) / TILE_PIXELS)));
    }
    auto autoforegroundOverlaysResult1 = settings.get_array("foregroundOverlays", JsonArray());
    if (!autoforegroundOverlaysResult1)
        return std::unexpected(std::move(autoforegroundOverlaysResult1.error()));
    auto foregroundOverlays = std::move((*autoforegroundOverlaysResult1));
    for (auto const& overlaySettings : foregroundOverlays) {
        auto autopositionResult1 = overlaySettings.get("position");
        if (!autopositionResult1)
            return std::unexpected(std::move(autopositionResult1.error()));
        auto autopositionResult2 = json_to_vec2f((*autopositionResult1));
        if (!autopositionResult2)
            return std::unexpected(std::move(autopositionResult2.error()));
        auto position = std::move((*autopositionResult2));
        auto overlayImageName = overlaySettings.get_string("image");
        if (!overlayImageName)
            return std::unexpected(std::move(overlayImageName.error()));
        auto image = AssetPath::relative_to(configPath, (*overlayImageName));
        auto autofullbrightResult1 = overlaySettings.get_bool("fullbright", false);
        if (!autofullbrightResult1)
            return std::unexpected(std::move(autofullbrightResult1.error()));
        auto fullbright = std::move((*autofullbrightResult1));
        Overlay overlay{.min = position, .image = std::move(image), .fullbright = fullbright};
        result.foregroundOverlays_.push_back(overlay);
        auto sizeResult = imageMetadata->image_size(overlay.image);
        if (!sizeResult)
            return std::unexpected(std::move(sizeResult.error()));
        auto imageSize = std::move((*sizeResult));
        result.region_.combine(RectI::with_size(Vec2I::floor(overlay.min),
                                                Vec2I::ceil(Vec2F(imageSize) / TILE_PIXELS)));
    }
    auto autoblockPositionResult1 = settings.get_array("blocksPosition", JsonArray{0, 0});
    if (!autoblockPositionResult1)
        return std::unexpected(std::move(autoblockPositionResult1.error()));
    auto autoblockPositionResult2 = json_to_vec2i((*autoblockPositionResult1));
    if (!autoblockPositionResult2)
        return std::unexpected(std::move(autoblockPositionResult2.error()));
    auto blockPosition = std::move((*autoblockPositionResult2));
    HashMap<Vec4B, BlockKey> blockKeys;
    auto materialDatabaseResult = root.material_database();
    if (!materialDatabaseResult)
        return std::unexpected(std::move(materialDatabaseResult.error()));
    auto const& materials = **materialDatabaseResult;
    auto autoblockKeyJsonResult1 = settings.get("blockKey", JsonArray());
    if (!autoblockKeyJsonResult1)
        return std::unexpected(std::move(autoblockKeyJsonResult1.error()));
    auto autoblockKeyJsonResult2 = assets->fetch_json((*autoblockKeyJsonResult1), configPath);
    if (!autoblockKeyJsonResult2)
        return std::unexpected(std::move(autoblockKeyJsonResult2.error()));
    auto blockKeyJson = std::move((*autoblockKeyJsonResult2));
    auto blockKeyConfigsResult = blockKeyJson.to_array();
    if (!blockKeyConfigsResult)
        return std::unexpected(std::move(blockKeyConfigsResult.error()));
    auto blockKeyConfigs = std::move(*blockKeyConfigsResult);
    for (auto const& blockKeyConfig : blockKeyConfigs) {
        auto autoforegroundMatResult1 = blockKeyConfig.get_string("foregroundMat", "");
        if (!autoforegroundMatResult1)
            return std::unexpected(std::move(autoforegroundMatResult1.error()));
        auto foregroundMat = std::move((*autoforegroundMatResult1));
        MaterialId foregroundMatId;
        if (foregroundMat == "") {
            foregroundMatId = STRUCTURE_MATERIAL_ID;
        } else {
            auto id = materials.material_id(foregroundMat);
            if (!id)
                return std::unexpected(std::move(id.error()));
            foregroundMatId = *id;
        }
        auto autoforegroundModResult1 = blockKeyConfig.get_string("foregroundMod", "");
        if (!autoforegroundModResult1)
            return std::unexpected(std::move(autoforegroundModResult1.error()));
        auto foregroundMod = std::move((*autoforegroundModResult1));
        ModId foregroundModId;
        if (foregroundMod == "") {
            foregroundModId = NO_MOD_ID;
        } else {
            auto id = materials.mod_id(foregroundMod);
            if (!id)
                return std::unexpected(std::move(id.error()));
            foregroundModId = *id;
        }
        auto autobackgroundMatResult1 = blockKeyConfig.get_string("backgroundMat", "");
        if (!autobackgroundMatResult1)
            return std::unexpected(std::move(autobackgroundMatResult1.error()));
        auto backgroundMat = std::move((*autobackgroundMatResult1));
        MaterialId backgroundMatId;
        if (backgroundMat == "") {
            backgroundMatId = STRUCTURE_MATERIAL_ID;
        } else {
            auto id = materials.material_id(backgroundMat);
            if (!id)
                return std::unexpected(std::move(id.error()));
            backgroundMatId = *id;
        }
        auto autobackgroundModResult1 = blockKeyConfig.get_string("backgroundMod", "");
        if (!autobackgroundModResult1)
            return std::unexpected(std::move(autobackgroundModResult1.error()));
        auto backgroundMod = std::move((*autobackgroundModResult1));
        ModId backgroundModId;
        if (backgroundMod == "") {
            backgroundModId = NO_MOD_ID;
        } else {
            auto id = materials.mod_id(backgroundMod);
            if (!id)
                return std::unexpected(std::move(id.error()));
            backgroundModId = *id;
        }
        auto autokeyField0Result1 = blockKeyConfig.get_bool("anchor", false);
        if (!autokeyField0Result1)
            return std::unexpected(std::move(autokeyField0Result1.error()));
        auto keyField0 = std::move((*autokeyField0Result1));
        auto autokeyField1Result1 = blockKeyConfig.get_bool("foregroundBlock", false);
        if (!autokeyField1Result1)
            return std::unexpected(std::move(autokeyField1Result1.error()));
        auto keyField1 = std::move((*autokeyField1Result1));
        auto keyField2 = std::move(foregroundMatId);
        auto autokeyField3Result1 = blockKeyConfig.get_bool("foregroundResidual", false);
        if (!autokeyField3Result1)
            return std::unexpected(std::move(autokeyField3Result1.error()));
        auto keyField3 = std::move((*autokeyField3Result1));
        auto autokeyField4Result1 = blockKeyConfig.get_bool("backgroundBlock", false);
        if (!autokeyField4Result1)
            return std::unexpected(std::move(autokeyField4Result1.error()));
        auto keyField4 = std::move((*autokeyField4Result1));
        auto keyField5 = std::move(backgroundMatId);
        auto autokeyField6Result1 = blockKeyConfig.get_bool("backgroundResidual", false);
        if (!autokeyField6Result1)
            return std::unexpected(std::move(autokeyField6Result1.error()));
        auto keyField6 = std::move((*autokeyField6Result1));
        auto autokeyField7Result1 = blockKeyConfig.get_string("object", "");
        if (!autokeyField7Result1)
            return std::unexpected(std::move(autokeyField7Result1.error()));
        auto keyField7 = std::move((*autokeyField7Result1));
        auto objectDirection =
            blockKeyConfig.get_string("objectDirection", "left").and_then([](String const& name) {
                return enum_value<DIRECTION_NAMES>(name);
            });
        if (!objectDirection)
            return std::unexpected(std::move(objectDirection.error()));
        auto keyField8 = *objectDirection;
        auto autokeyField9Result1 = blockKeyConfig.get_object("objectParameters", JsonObject());
        if (!autokeyField9Result1)
            return std::unexpected(std::move(autokeyField9Result1.error()));
        auto keyField9 = std::move((*autokeyField9Result1));
        auto autokeyField10Result1 = blockKeyConfig.get_bool("objectResidual", false);
        if (!autokeyField10Result1)
            return std::unexpected(std::move(autokeyField10Result1.error()));
        auto keyField10 = std::move((*autokeyField10Result1));
        auto autokeyField11Result1 = blockKeyConfig.get("flags", JsonArray());
        if (!autokeyField11Result1)
            return std::unexpected(std::move(autokeyField11Result1.error()));
        auto autokeyField11Result2 = json_to_string_list((*autokeyField11Result1));
        if (!autokeyField11Result2)
            return std::unexpected(std::move(autokeyField11Result2.error()));
        auto keyField11 = std::move((*autokeyField11Result2));
        auto foregroundColor = read_material_field(blockKeyConfig, "foregroundMatColor",
                                                   DEFAULT_MATERIAL_COLOR_VARIANT);
        if (!foregroundColor)
            return std::unexpected(std::move(foregroundColor.error()));
        auto backgroundColor = read_material_field(blockKeyConfig, "backgroundMatColor",
                                                   DEFAULT_MATERIAL_COLOR_VARIANT);
        if (!backgroundColor)
            return std::unexpected(std::move(backgroundColor.error()));
        auto foregroundHue =
            read_material_field(blockKeyConfig, "foregroundMatHue", MaterialHue{0});
        if (!foregroundHue)
            return std::unexpected(std::move(foregroundHue.error()));
        auto backgroundHue =
            read_material_field(blockKeyConfig, "backgroundMatHue", MaterialHue{0});
        if (!backgroundHue)
            return std::unexpected(std::move(backgroundHue.error()));
        auto keyField16 = std::move(foregroundModId);
        auto keyField17 = std::move(backgroundModId);
        BlockKey blockKey{.anchor = keyField0,
                          .foregroundBlock = keyField1,
                          .foregroundMat = keyField2,
                          .foregroundResidual = keyField3,
                          .backgroundBlock = keyField4,
                          .backgroundMat = keyField5,
                          .backgroundResidual = keyField6,
                          .object = keyField7,
                          .objectDirection = keyField8,
                          .objectParameters = keyField9,
                          .objectResidual = keyField10,
                          .flags = keyField11,
                          .foregroundMatColor = *foregroundColor,
                          .backgroundMatColor = *backgroundColor,
                          .foregroundMatHue = *foregroundHue,
                          .backgroundMatHue = *backgroundHue,
                          .foregroundMatMod = keyField16,
                          .backgroundMatMod = keyField17};
        auto colorValue = blockKeyConfig.get("value");
        if (!colorValue)
            return std::unexpected(std::move(colorValue.error()));
        auto color = block_key_color(*colorValue);
        if (!color)
            return std::unexpected(std::move(color.error()));
        blockKeys[color->to_rgba()] = std::move(blockKey);
    }
    std::optional<Vec2I> anchorPosition;
    auto autohasBlockImageResult1 = settings.contains("blockImage");
    if (!autohasBlockImageResult1)
        return std::unexpected(std::move(autohasBlockImageResult1.error()));
    auto hasBlockImage = std::move((*autohasBlockImageResult1));
    if (hasBlockImage) {
        auto blockImageName = settings.get_string("blockImage");
        if (!blockImageName)
            return std::unexpected(std::move(blockImageName.error()));
        auto blockImage = assets->image(AssetPath::relative_to(configPath, (*blockImageName)));
        if (!blockImage)
            return std::unexpected(std::move(blockImage.error()));
        auto blocksImage = std::move((*blockImage));
        const BlockKey defaultBlockKey = {.anchor = false,
                                          .foregroundBlock = false,
                                          .foregroundMat = STRUCTURE_MATERIAL_ID,
                                          .foregroundResidual = false,
                                          .backgroundBlock = false,
                                          .backgroundMat = STRUCTURE_MATERIAL_ID,
                                          .backgroundResidual = false,
                                          .object = String(),
                                          .objectDirection = Direction::Left,
                                          .objectParameters = Json(),
                                          .objectResidual = false,
                                          .flags = StringList(),
                                          .foregroundMatColor =
                                              static_cast<MaterialColorVariant>(0),
                                          .backgroundMatColor =
                                              static_cast<MaterialColorVariant>(0),
                                          .foregroundMatHue = static_cast<MaterialHue>(0),
                                          .backgroundMatHue = static_cast<MaterialHue>(0),
                                          .foregroundMatMod = NO_MOD_ID,
                                          .backgroundMatMod = NO_MOD_ID};

        for (std::size_t y = 0; y < blocksImage->height(); ++y) {
            for (std::size_t x = 0; x < blocksImage->width(); ++x) {
                auto pixel = blocksImage->get_rgb(x, y);
                if (!pixel)
                    return std::unexpected(std::move(pixel.error()));
                auto blockKey = blockKeys.value(*pixel, defaultBlockKey);
                auto pos = blockPosition + Vec2I(x, y);

                if (blockKey.anchor) {
                    if (anchorPosition)
                        return std::unexpected(WorldStructureException(
                            Star::format("Multiple anchor points defined in blockImage, first "
                                         "point is at {}, second at {}",
                                         *anchorPosition, pos)));
                    anchorPosition = pos;
                }

                if (blockKey.foregroundBlock)
                    result.foregroundBlocks_.push_back(
                        {.position = pos,
                         .materialId = blockKey.foregroundMat,
                         .residual = blockKey.foregroundResidual,
                         .materialColor = blockKey.foregroundMatColor,
                         .materialHue = blockKey.foregroundMatHue,
                         .materialMod = blockKey.foregroundMatMod});
                if (blockKey.backgroundBlock)
                    result.backgroundBlocks_.push_back(
                        {.position = pos,
                         .materialId = blockKey.backgroundMat,
                         .residual = blockKey.backgroundResidual,
                         .materialColor = blockKey.backgroundMatColor,
                         .materialHue = blockKey.foregroundMatHue,
                         .materialMod = blockKey.foregroundMatMod});

                if (!blockKey.object.empty())
                    result.objects_.push_back(Object{.position = pos,
                                                     .name = blockKey.object,
                                                     .direction = blockKey.objectDirection,
                                                     .parameters = blockKey.objectParameters,
                                                     .residual = blockKey.objectResidual});

                for (auto const& flag : blockKey.flags)
                    result.flaggedBlocks_[flag].push_back(pos);

                result.region_.combine(pos);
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
    auto overlayFromJson = [](Json const& v) -> std::expected<Overlay, StarException> {
        auto autofield0Result1 = v.get("min");
        if (!autofield0Result1)
            return std::unexpected(std::move(autofield0Result1.error()));
        auto autofield0Result2 = json_to_vec2f((*autofield0Result1));
        if (!autofield0Result2)
            return std::unexpected(std::move(autofield0Result2.error()));
        auto field0 = std::move((*autofield0Result2));
        auto imagePath = v.get_string("image");
        if (!imagePath)
            return std::unexpected(std::move(imagePath.error()));
        auto field1 = std::move((*imagePath));
        auto autofield2Result1 = v.get_bool("fullbright");
        if (!autofield2Result1)
            return std::unexpected(std::move(autofield2Result1.error()));
        auto field2 = std::move((*autofield2Result1));
        return Overlay{.min = std::move(field0),
                       .image = std::move(field1),
                       .fullbright = std::move(field2)};
    };
    auto blockFromJson = [](Json const& value) -> std::expected<Block, StarException> {
        auto position = value.get("position").and_then(json_to_vec2i);
        if (!position)
            return std::unexpected(std::move(position.error()));
        auto materialId = value.get("materialId").and_then([](Json const& id) {
            return checked_material_value<MaterialId>(id, "materialId");
        });
        if (!materialId)
            return std::unexpected(std::move(materialId.error()));
        auto residual = value.get_bool("residual");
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
    auto objectFromJson = [](Json const& v) -> std::expected<Object, StarException> {
        auto autofield0Result1 = v.get("position");
        if (!autofield0Result1)
            return std::unexpected(std::move(autofield0Result1.error()));
        auto autofield0Result2 = json_to_vec2i((*autofield0Result1));
        if (!autofield0Result2)
            return std::unexpected(std::move(autofield0Result2.error()));
        auto field0 = std::move((*autofield0Result2));
        auto autofield1Result1 = v.get_string("name");
        if (!autofield1Result1)
            return std::unexpected(std::move(autofield1Result1.error()));
        auto field1 = std::move((*autofield1Result1));
        auto direction = v.get_string("direction").and_then([](String const& name) {
            return enum_value<DIRECTION_NAMES>(name);
        });
        if (!direction)
            return std::unexpected(std::move(direction.error()));
        auto field2 = *direction;
        auto autofield3Result1 = v.get("parameters", {});
        if (!autofield3Result1)
            return std::unexpected(std::move(autofield3Result1.error()));
        auto field3 = std::move((*autofield3Result1));
        auto autofield4Result1 = v.get_bool("residual", false);
        if (!autofield4Result1)
            return std::unexpected(std::move(autofield4Result1.error()));
        auto field4 = std::move((*autofield4Result1));
        return Object{.position = std::move(field0),
                      .name = std::move(field1),
                      .direction = std::move(field2),
                      .parameters = std::move(field3),
                      .residual = std::move(field4)};
    };
    auto encodedRegion = store.get("region");
    if (!encodedRegion)
        return std::unexpected(std::move(encodedRegion.error()));
    auto decodedRegion = json_to_recti((*encodedRegion));
    if (!decodedRegion)
        return std::unexpected(std::move(decodedRegion.error()));
    result.region_ = std::move((*decodedRegion));
    auto encodedAnchor = store.get("anchorPosition");
    if (!encodedAnchor)
        return std::unexpected(std::move(encodedAnchor.error()));
    auto decodedAnchor = json_to_vec2i((*encodedAnchor));
    if (!decodedAnchor)
        return std::unexpected(std::move(decodedAnchor.error()));
    result.anchorPosition_ = std::move((*decodedAnchor));
    auto storedConfig = store.get("config");
    if (!storedConfig)
        return std::unexpected(std::move(storedConfig.error()));
    result.config_ = std::move((*storedConfig));
    auto autobackgroundOverlaysResult1 = store.get_array("backgroundOverlays");
    if (!autobackgroundOverlaysResult1)
        return std::unexpected(std::move(autobackgroundOverlaysResult1.error()));
    auto backgroundOverlays = std::move((*autobackgroundOverlaysResult1));
    for (auto const& value : backgroundOverlays) {
        auto parsed = overlayFromJson(value);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        result.backgroundOverlays_.push_back(std::move(*parsed));
    }
    auto autoforegroundOverlaysResult1 = store.get_array("foregroundOverlays");
    if (!autoforegroundOverlaysResult1)
        return std::unexpected(std::move(autoforegroundOverlaysResult1.error()));
    auto foregroundOverlays = std::move((*autoforegroundOverlaysResult1));
    for (auto const& value : foregroundOverlays) {
        auto parsed = overlayFromJson(value);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        result.foregroundOverlays_.push_back(std::move(*parsed));
    }
    auto autobackgroundBlocksResult1 = store.get_array("backgroundBlocks");
    if (!autobackgroundBlocksResult1)
        return std::unexpected(std::move(autobackgroundBlocksResult1.error()));
    auto backgroundBlocks = std::move((*autobackgroundBlocksResult1));
    for (auto const& value : backgroundBlocks) {
        auto parsed = blockFromJson(value);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        result.backgroundBlocks_.push_back(std::move(*parsed));
    }
    auto autoforegroundBlocksResult1 = store.get_array("foregroundBlocks");
    if (!autoforegroundBlocksResult1)
        return std::unexpected(std::move(autoforegroundBlocksResult1.error()));
    auto foregroundBlocks = std::move((*autoforegroundBlocksResult1));
    for (auto const& value : foregroundBlocks) {
        auto parsed = blockFromJson(value);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        result.foregroundBlocks_.push_back(std::move(*parsed));
    }
    auto autoobjectsResult1 = store.get_array("objects");
    if (!autoobjectsResult1)
        return std::unexpected(std::move(autoobjectsResult1.error()));
    auto objects = std::move((*autoobjectsResult1));
    for (auto const& value : objects) {
        auto parsed = objectFromJson(value);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        result.objects_.push_back(std::move(*parsed));
    }
    auto autoflaggedBlocksResult1 = store.get_object("flaggedBlocks");
    if (!autoflaggedBlocksResult1)
        return std::unexpected(std::move(autoflaggedBlocksResult1.error()));
    auto flaggedBlocks = std::move((*autoflaggedBlocksResult1));
    for (auto const& pair : flaggedBlocks) {
        auto values = pair.second.to_array();
        if (!values)
            return std::unexpected(std::move(values.error()));
        auto& blocks = result.flaggedBlocks_[pair.first];
        for (auto const& value : *values) {
            auto position = json_to_vec2i(value);
            if (!position)
                return std::unexpected(std::move(position.error()));
            blocks.push_back(*position);
        }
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

auto WorldStructure::flagged_blocks(String const& flag) const -> List<Vec2I> {
    return flaggedBlocks_.value(flag);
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
            return std::unexpected(std::move(stored.error()));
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
