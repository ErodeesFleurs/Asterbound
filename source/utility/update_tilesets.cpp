#include <cstdio>
import star.tileset_database;
import star.native_runtime;
import star.json_extra;
import star.json;
import star.list;
import star.bi_map;
import star.data_stream;
import star.ordered_map;
import star.thread;
import star.io_device;
import star.image;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.ref_ptr;
import star.id_map;
import star.random;
import star.periodic;
import star.periodic_function;
import star.casting;
import star.strong_typedef;
import star.set;
import star.color;
import star.lua;
import star.vector;
import star.game_types;
import star.material_types;
import star.audio;
import star.map;
import star.string;
import star.ordered_set;
import std;
import star.format;
import star.output_proxy;
import star.logging;
import star.listener;

import star.collision_block;
import star.item_descriptor;
import star.asset_source;
import star.assets;
import star.lua_components;
import star.lua_animation_component;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.entity;
import star.tile_damage;
import star.interaction_types;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.tile_entity;
import star.status_effect_entity;
import star.scripted_entity;
import star.chat_action;
import star.chatty_entity;
import star.wiring;
import star.wire_entity;
import star.inspectable_entity;
import star.animated_part_set;
import star.drawable;
import star.animation;
import star.particle;
import star.mixer;
import star.light_source;
import star.networked_animator;
import star.damage_types;
import star.entity_rendering_types;
import star.entity_rendering;
import star.object;
import star.option_parser;
import star.version_option_parser;
import star.root_base;
import star.configuration;
import star.root;
import star.root_loader;
import star.tileset_updater;

import star.liquids_database;
import star.material_database;
import star.object_database;

import star.algorithm;
using namespace Star;

String const InboundNode = "/tilesets/inboundnode.png";
String const OutboundNode = "/tilesets/outboundnode.png";
Vec3B const SourceLiquidBorderColor(0x80, 0x80, 0x00);

[[nodiscard]]
std::expected<void, StarException> scanMaterials(Root& root, TilesetUpdater& updater) {
    auto materials_result = root.material_database();
    if (!materials_result)
        return std::unexpected(std::move(materials_result.error()));
    auto const& materials = **materials_result;
    auto assets_result = root.assets();
    if (!assets_result)
        return std::unexpected(std::move(assets_result.error()));
    auto const& assets = **assets_result;
    for (auto const& material_name : materials.material_names()) {
        auto id = materials.material_id(material_name);
        if (!id)
            return std::unexpected(std::move(id.error()));
        auto asset = materials.material_asset(*id);
        if (!asset)
            return std::unexpected(std::move(asset.error()));
        if (!*asset)
            continue;
        auto source = assets.asset_source((*asset)->get().path);
        if (!source)
            return std::unexpected(std::move(source.error()));
        auto render_profile = materials.material_render_profile(*id);
        if (!render_profile)
            continue;
        auto tileset = materials.material_category(*id);
        if (!tileset)
            return std::unexpected(std::move(tileset.error()));
        auto const& profile = render_profile->get();
        auto image_path = profile.piece_image(profile.representative_piece, 0);
        if (!image_path)
            return std::unexpected(std::move(image_path.error()));
        auto image = assets.image(*image_path);
        if (!image)
            return std::unexpected(std::move(image.error()));
        auto short_description = materials.material_short_description(*id);
        if (!short_description)
            return std::unexpected(std::move(short_description.error()));
        auto description = materials.material_description(*id);
        if (!description)
            return std::unexpected(std::move(description.error()));
        Json properties = JsonObject{{"material", material_name},
                                     {"//name", material_name},
                                     {"//shortdescription", *short_description},
                                     {"//description", *description}};
        auto category = tileset->to_lower();
        if (!category)
            return std::unexpected(std::move(category.error()));
        updater.defineTile(std::make_shared<Tile>(
            Tile{*source, "materials", *category, material_name, *image, properties}));
    }
    return {};
}

// imagePosition might not be aligned to a whole number, i.e. the image origin
// might not align with the tile grid. We do, however want Tile Objects in Tiled
// to be grid-aligned (valid positions are offset relative to the grid not
// completely free-form), so we correct the alignment by adding padding to the
// image that we export.
// We're going to ignore the fact that some objects have imagePositions that
// aren't even aligned _to pixels_ (e.g. giftsmallmonsterbox).
Vec2U objectPositionPadding(Vec2I imagePosition) {
    int pixelsX = imagePosition.x();
    int pixelsY = imagePosition.y();

    // Unsigned modulo operation gives the padding to use (in pixels)
    unsigned padX = (unsigned)pixelsX % tile_pixels;
    unsigned padY = (unsigned)pixelsY % tile_pixels;
    return Vec2U(padX, padY);
}

[[nodiscard]]
std::expected<StringSet, StarException> categorizeObject(Root& root, String const& objectName,
                                                         Vec2U imageSize) {
    if (imageSize[0] >= 256 || imageSize[1] >= 256)
        return StringSet{"huge-objects"};
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto objects = root.object_database();
    if (!objects)
        return std::unexpected(std::move(objects.error()));
    auto defaults = (*assets)->json("/objects/defaultCategories.config");
    if (!defaults)
        return std::unexpected(std::move(defaults.error()));
    auto config = (*objects)->get_config(objectName);
    if (!config)
        return std::unexpected(std::move(config.error()));
    StringSet categories;
    auto category = defaults->get_string("category");
    if (!category)
        return std::unexpected(std::move(category.error()));
    if ((*config)->category != *category)
        categories.insert("objects-by-category/" + (*config)->category);
    for (auto const& tag : (*config)->colony_tags)
        categories.insert("objects-by-colonytag/" + tag);
    auto type = defaults->get_string("objectType");
    if (!type)
        return std::unexpected(std::move(type.error()));
    if ((*config)->type != *type)
        categories.insert("objects-by-type/" + (*config)->type);
    auto race = defaults->get_string("race");
    if (!race)
        return std::unexpected(std::move(race.error()));
    if ((*config)->race != *race)
        categories.insert("objects-by-race/" + (*config)->race);
    if (categories.empty())
        categories.insert("objects-uncategorized");
    StringSet result;
    for (auto const& entry : categories) {
        auto lowered = entry.to_lower();
        if (!lowered)
            return std::unexpected(std::move(lowered.error()));
        result.insert(std::move(*lowered));
    }
    return result;
}

[[nodiscard]]
std::expected<void, StarException>
drawNodes(Assets const& assets, std::shared_ptr<::Star::Image> const& image, Vec2I imagePosition,
          JsonArray nodes, String nodeImagePath) {
    auto nodeImage = assets.image(nodeImagePath);
    if (!nodeImage)
        return std::unexpected(std::move(nodeImage.error()));
    for (Json const& node : nodes) {
        auto position = json_to_vec2i(node);
        if (!position)
            return std::unexpected(std::move(position.error()));
        Vec2I nodePos = *position * tile_pixels + Vec2I(0, tile_pixels - (*nodeImage)->height());
        Vec2U nodeImagePos = Vec2U(nodePos - imagePosition);
        auto drawn = image->draw_into(nodeImagePos, **nodeImage);
        if (!drawn)
            return std::unexpected(std::move(drawn.error()));
    }
    return {};
}

[[nodiscard]]
std::expected<void, StarException>
defineObjectOrientation(Root& root, TilesetUpdater& updater, String const& objectName,
                        List<std::shared_ptr<::Star::ObjectOrientation>> const& orientations,
                        int orientationIndex) {
    auto assetsResult = root.assets();
    if (!assetsResult)
        return std::unexpected(std::move(assetsResult.error()));
    auto assets = *assetsResult;
    auto objectsResult = root.object_database();
    if (!objectsResult)
        return std::unexpected(std::move(objectsResult.error()));
    auto objects = *objectsResult;

    std::shared_ptr<::Star::ObjectOrientation> orientation = orientations[orientationIndex];

    Vec2I imagePosition = Vec2I(orientation->image_position * tile_pixels);

    List<std::shared_ptr<::Star::Image const>> layers;
    unsigned width = 0, height = 0;
    for (auto const& imageLayer : orientation->image_layers) {
        auto path = AssetPath::join(imageLayer.image_part().image);
        String imageName = path.replace_tags(StringMap<String>{}, true, "default");
        auto loaded = assets->image(imageName);
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        auto image = *loaded;
        layers.push_back(image);
        width = std::max(width, image->width());
        height = std::max(height, image->height());
    }

    Vec2U imagePadding = objectPositionPadding(imagePosition);
    imagePosition -= Vec2I(imagePadding);

    // Padding is added to the right hand side as well as the left so that
    // when objects are flipped in the editor, they're still aligned correctly.
    Vec2U imageSize(width + 2 * imagePadding.x(), height + imagePadding.y());

    std::shared_ptr<::Star::Image> combinedImage =
        std::make_shared<Image>(imageSize, PixelFormat::RGBA32);
    combinedImage->fill(Vec4B(0, 0, 0, 0));
    for (std::shared_ptr<::Star::Image const> const& layer : layers) {
        auto drawn = combinedImage->draw_into(imagePadding, *layer);
        if (!drawn)
            return std::unexpected(std::move(drawn.error()));
    }

    // Overlay the image with the wiring nodes:
    auto objectConfig = objects->get_config(objectName);
    if (!objectConfig)
        return std::unexpected(std::move(objectConfig.error()));
    auto inputNodes = (*objectConfig)->config.get_array("inputNodes", {});
    if (!inputNodes)
        return std::unexpected(std::move(inputNodes.error()));
    auto inputsDrawn = drawNodes(*assets, combinedImage, imagePosition, *inputNodes, InboundNode);
    if (!inputsDrawn)
        return std::unexpected(std::move(inputsDrawn.error()));
    auto outputNodes = (*objectConfig)->config.get_array("outputNodes", {});
    if (!outputNodes)
        return std::unexpected(std::move(outputNodes.error()));
    auto outputsDrawn =
        drawNodes(*assets, combinedImage, imagePosition, *outputNodes, OutboundNode);
    if (!outputsDrawn)
        return std::unexpected(std::move(outputsDrawn.error()));
    auto example = objects->create_object(objectName);
    if (!example)
        return std::unexpected(std::move(example.error()));
    auto shortDescription = (*example)->short_description();
    if (!shortDescription)
        return std::unexpected(std::move(shortDescription.error()));
    auto description = (*example)->description();
    if (!description)
        return std::unexpected(std::move(description.error()));
    JsonObject properties{{"object", objectName},
                          {"imagePositionX", Star::to_string(imagePosition.x())},
                          {"imagePositionY", Star::to_string(imagePosition.y())},
                          {"//shortdescription", *shortDescription},
                          {"//description", *description}};
    if (orientation->direction_affinity.has_value()) {
        Direction direction = *orientation->direction_affinity;
        if (orientation->flip_images)
            direction = -direction;
        auto directionName = enum_name<direction_names>(direction);
        if (!directionName)
            return std::unexpected(std::move(directionName.error()));
        properties["tilesetDirection"] = String(*directionName);
    }

    auto tilesets = categorizeObject(root, objectName, imageSize);
    if (!tilesets)
        return std::unexpected(std::move(tilesets.error()));

    // tileName becomes part of the filename for the tile's image. Different
    // orientations require different images, so the tileName must be different
    // for each orientation.
    String tileName = objectName;
    if (orientationIndex != 0)
        tileName += "_orientation" + Star::to_string(orientationIndex);
    properties["//name"] = tileName;
    auto source = assets->asset_source((*objectConfig)->path);
    if (!source)
        return std::unexpected(std::move(source.error()));
    for (String const& tileset : *tilesets) {
        std::shared_ptr<::Star::Tile> tile = std::make_shared<Tile>(
            Tile{*source, "objects", tileset, tileName, combinedImage, properties});
        updater.defineTile(tile);
    }
    return {};
}

[[nodiscard]]
std::expected<void, StarException> scanObjects(Root& root, TilesetUpdater& updater) {
    auto objects = root.object_database();
    if (!objects)
        return std::unexpected(std::move(objects.error()));
    for (String const& objectName : (*objects)->all_objects()) {
        auto orientations = (*objects)->get_orientations(objectName);
        if (!orientations)
            return std::unexpected(std::move(orientations.error()));
        if ((*orientations)->empty()) {
            auto warning =
                root.logger().warn("Object {} has no orientations and will not be exported",
                                   objectName);
            if (!warning)
                return std::unexpected(std::move(warning.error()));
            continue;
        }
        auto const& orientation = (**orientations)[0];
        auto first = defineObjectOrientation(root, updater, objectName, **orientations, 0);
        if (!first)
            return std::unexpected(std::move(first.error()));
        for (unsigned i = 1; i < (*orientations)->size(); ++i) {
            if (i >= 2 || orientation->image_position != (**orientations)[i]->image_position) {
                auto exported =
                    defineObjectOrientation(root, updater, objectName, **orientations, i);
                if (!exported)
                    return std::unexpected(std::move(exported.error()));
            }
        }
    }
    return {};
}

[[nodiscard]]
std::expected<void, StarException> scanLiquids(Root& root, TilesetUpdater& updater) {
    auto liquids = root.liquids_database();
    if (!liquids)
        return std::unexpected(std::move(liquids.error()));
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    Vec2U imageSize(tile_pixels, tile_pixels);
    for (auto const& liquid : (*liquids)->all_liquid_settings()) {
        auto image = std::make_shared<Image>(imageSize, PixelFormat::RGBA32);
        image->fill(liquid.liquid_color);
        auto asset_source = (*assets)->asset_source(liquid.path);
        if (!asset_source)
            return std::unexpected(std::move(asset_source.error()));
        JsonObject properties{{"liquid", liquid.name}, {"//name", liquid.name}};
        updater.defineTile(std::make_shared<Tile>(
            Tile{*asset_source, "liquids", "liquids", liquid.name, image, properties}));
        auto sourceImage = std::make_shared<Image>(imageSize, PixelFormat::RGBA32);
        auto copied = sourceImage->copy_into(Vec2U(), *image);
        if (!copied)
            return std::unexpected(std::move(copied.error()));
        auto horizontal =
            sourceImage->fill_rect(Vec2U(), Vec2U(image->width(), 1), SourceLiquidBorderColor);
        if (!horizontal)
            return std::unexpected(std::move(horizontal.error()));
        auto vertical =
            sourceImage->fill_rect(Vec2U(), Vec2U(1, image->height()), SourceLiquidBorderColor);
        if (!vertical)
            return std::unexpected(std::move(vertical.error()));
        String source_name = liquid.name + "_source";
        properties["source"] = "true";
        properties["//name"] = source_name;
        properties["//shortdescription"] = "Endless " + liquid.name;
        updater.defineTile(std::make_shared<Tile>(
            Tile{*asset_source, "liquids", "liquids", source_name, sourceImage, properties}));
    }
    return {};
}

int main(int argc, char** argv) {
    auto nativeRuntime = NativeRuntime::create();
    if (!nativeRuntime) {
        if (auto written =
                Star::print(*stderr, "exception caught: {}\n",
                            Star::output_exception(ExceptionDiagnostic(nativeRuntime.error()),
                                                   true));
            !written)
            return 1;
        return 1;
    }
    auto run = [&]() -> std::expected<int, StarException> {
        auto root_loader = RootLoader::create({{}, {}, {}, LogLevel::Error, false, {}});
        if (!root_loader)
            return std::unexpected(std::move(root_loader.error()));
        root_loader->set_summary("Updates Tiled JSON tilesets in unpacked assets directories");
        auto initialized = root_loader->command_init_or_die(native_arguments(argc, argv));
        if (!initialized)
            return std::unexpected(std::move(initialized.error()));
        auto& root = initialized->first;
        TilesetUpdater updater(root->logger());
        auto assets = root->assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        for (String const& source : (*assets)->asset_sources()) {
            auto logged = root->logger().info("Assets source: \"{}\"", source);
            if (!logged)
                return std::unexpected(std::move(logged.error()));
            auto defined = updater.defineAssetSource(source);
            if (!defined)
                return std::unexpected(std::move(defined.error()));
        }
        auto materials = scanMaterials(*root, updater);
        if (!materials)
            return std::unexpected(std::move(materials.error()));
        auto objects = scanObjects(*root, updater);
        if (!objects)
            return std::unexpected(std::move(objects.error()));
        auto liquids = scanLiquids(*root, updater);
        if (!liquids)
            return std::unexpected(std::move(liquids.error()));
        auto exported = updater.exportTilesets();
        if (!exported)
            return std::unexpected(std::move(exported.error()));
        return 0;
    };
    auto result = run();
    if (!result) {
        if (auto written =
                Star::print(*stderr, "exception caught: {}\n",
                            Star::output_exception(ExceptionDiagnostic(result.error()), true));
            !written)
            return 1;
        return 1;
    }
    return *result;
}
