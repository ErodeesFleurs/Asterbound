import star.animation_timing;
import star.output_proxy;
import star.memory;
import star.json_extra;
import star.json;
import star.id_map;
import star.random;
import star.periodic_function;
import star.ordered_map;
import star.lru_cache;
import star.thread;
import star.time;
import star.ttl_cache;
import star.game_types;
import star.material_types;
import star.data_stream;
import star.bi_map;
import star.string;
import star.color;
import star.list;
import star.rect;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.set;
import star.vector;
import star.strong_typedef;
import star.casting;
import star.rpc_promise;
import star.logging;
import star.math_common;
import star.periodic;
import star.lua;
import star.audio;
import star.map;
import star.io_device;
import star.ref_ptr;
import star.listener;
import std;
import star.format;
import star.weighted_pool;

import star.lua_root;
import star.utility_lua_bindings;
import star.item_descriptor;
import star.drawable;
import star.animation;
import star.particle;
import star.tile_damage;
import star.damage_types;
import star.status_types;
import star.entity_rendering_types;
import star.lua_components;
import star.status_effect_entity;
import star.scripted_entity;
import star.chat_action;
import star.chatty_entity;
import star.wiring;
import star.wire_entity;
import star.inspectable_entity;
import star.animated_part_set;
import star.mixer;
import star.networked_animator;
import star.entity_rendering;
import star.object;
import star.world_geometry;
import star.damage;
import star.entity;
import star.interaction_types;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.tile_entity;
import star.tile_modification;
import star.force_regions;
import star.world;
import star.world_services;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.content_runtime;
import star.resource_graph;
import star.container_entity;
import star.item_recipe;
import star.container_object;
import star.collision_block;

import star.object_database;
import star.teleporter_object;
import star.physics_object;
import star.loungeable_object;
import star.farmable_object;
import star.material_database;
import star.image_metadata_database;
import star.rebuilder;

import star.light_source;

import star.data_stream_devices;

import star.net_compatibility;
import star.byte_array;
import star.algorithm;
namespace Star {

std::expected<ObjectOrientation::ParticleEmissionEntry, StarException>
ObjectOrientation::parse_particle_emitter(Root& root, String const& path, Json const& config) {
    auto rate = config.get_float("emissionRate", 0.0f);
    if (!rate)
        return std::unexpected(std::move(rate.error()).with_context("Reading object emissionRate"));
    if (!is_finite(*rate))
        return std::unexpected(
            ObjectException::format("Object '{}' particle emissionRate must be finite", path));
    auto variance = config.get_float("emissionVariance", 0.0f);
    if (!variance)
        return std::unexpected(
            std::move(variance.error()).with_context("Reading object emissionVariance"));
    if (!is_finite(*variance))
        return std::unexpected(
            ObjectException::format("Object '{}' particle emissionVariance must be finite", path));
    // Nonpositive base rates disable emission. Stock emitters can legitimately
    // sample zero or a negative rate; the signed cooldown is handled at birth.
    if (*rate > 0.0f) {
        if (*variance < 0.0f)
            return std::unexpected(
                ObjectException::format("Object '{}' enabled emissionVariance must be nonnegative",
                                        path));
        constexpr double MAX_RATE = std::numeric_limits<float>::max();
        constexpr double MIN_RATE = 1.0 / MAX_RATE;
        double minimum = static_cast<double>(*rate) - *variance;
        double maximum = static_cast<double>(*rate) + *variance;
        if (maximum > MAX_RATE || *rate < MIN_RATE || (minimum > 0.0 && minimum < MIN_RATE))
            return std::unexpected(
                ObjectException::format("Object '{}' particle emissionRate +/- emissionVariance "
                                        "has an out-of-range rate or cooldown",
                                        path));
    }
    ParticleEmissionEntry result;
    result.particleEmissionRate = *rate;
    result.particleEmissionRateVariance = *variance;
    auto particleConfigResult = config.get_object("particle", JsonObject());
    if (!particleConfigResult)
        return std::unexpected(std::move(particleConfigResult.error()));
    auto particleConfig = std::move(*particleConfigResult);
    auto particleResult = Particle::create(root, particleConfig, path);
    if (!particleResult)
        return std::unexpected(std::move(particleResult.error()));
    auto particle = std::move(*particleResult);
    result.particle = std::move(particle);
    auto particleVarianceConfigResult = config.get_object("particleVariance", JsonObject());
    if (!particleVarianceConfigResult)
        return std::unexpected(std::move(particleVarianceConfigResult.error()));
    auto particleVarianceConfig = std::move(*particleVarianceConfigResult);
    auto particleVarianceResult = Particle::create(root, particleVarianceConfig, path);
    if (!particleVarianceResult)
        return std::unexpected(std::move(particleVarianceResult.error()));
    auto particleVariance = std::move(*particleVarianceResult);
    result.particleVariance = std::move(particleVariance);
    auto originConfigResult =
        config.get("pixelOrigin", JsonArray{TILE_PIXELS / 2, TILE_PIXELS / 2});
    if (!originConfigResult)
        return std::unexpected(std::move(originConfigResult.error()));
    auto originConfig = std::move(*originConfigResult);
    auto originResult = json_to_vec2f(originConfig);
    if (!originResult)
        return std::unexpected(std::move(originResult.error()));
    auto origin = std::move(*originResult);
    result.particle.position += origin / TILE_PIXELS;
    auto placeInSpacesResult = config.get_bool("placeInSpaces", false);
    if (!placeInSpacesResult)
        return std::unexpected(std::move(placeInSpacesResult.error()));
    auto placeInSpaces = std::move(*placeInSpacesResult);
    result.placeInSpaces = placeInSpaces;
    return result;
}

std::expected<bool, StarException> ObjectOrientation::placement_valid(World const& world,
                                                                      Vec2I const& position) const {
    for (Vec2I space : spaces) {
        space += position;
        auto occupiedResult = world.tile_is_occupied(space, TileLayer::Foreground, false, true);
        if (!occupiedResult)
            return std::unexpected(std::move(occupiedResult.error()));
        auto occupied = std::move(*occupiedResult);
        if (occupied)
            return false;
        auto protectedTile = world.is_tile_protected(space);
        if (protectedTile)
            return false;
    }
    return true;
}

std::expected<bool, StarException> ObjectOrientation::anchors_valid(World const& world,
                                                                    Vec2I const& position) const {
    if (anchors.empty())
        return true;
    auto materialDatabaseResult = world.services().content.get<MaterialDatabase>();
    if (!materialDatabaseResult)
        return std::unexpected(std::move(materialDatabaseResult.error()));
    auto materialDatabase = std::move(*materialDatabaseResult);
    bool anyValid = false;
    for (auto const& anchor : anchors) {
        auto space = position + anchor.position;
        auto valid = [&]() -> std::expected<bool, StarException> {
            auto connectableResult = world.is_tile_connectable(space, anchor.layer);
            if (!connectableResult)
                return std::unexpected(std::move(connectableResult.error()));
            auto connectable = std::move(*connectableResult);
            if (!connectable)
                return false;
            if (anchor.tilled) {
                auto tilledResult = materialDatabase->is_tilled_mod(world.mod(space, anchor.layer));
                if (!tilledResult)
                    return std::unexpected(std::move(tilledResult.error()));
                auto tilled = std::move(*tilledResult);
                if (!tilled)
                    return false;
            }
            if (anchor.soil) {
                auto soilResult = materialDatabase->is_soil(world.material(space, anchor.layer));
                if (!soilResult)
                    return std::unexpected(std::move(soilResult.error()));
                auto soil = std::move(*soilResult);
                if (!soil)
                    return false;
            }
            if (anchor.material && world.material(space, anchor.layer) != *anchor.material)
                return false;
            return true;
        }();
        if (!valid)
            return std::unexpected(std::move(valid.error()));
        if (*valid)
            anyValid = true;
        else if (!anchorAny)
            return false;
    }
    return anyValid;
}

std::expected<std::size_t, StarException> ObjectConfig::find_valid_orientation(
    std::span<std::shared_ptr<ObjectOrientation> const> orientations, World const& world,
    Vec2I const& position, std::optional<Direction> directionAffinity) {
    // Each candidate belongs to exactly one pass. Within a pass keep asset order.
    for (int pass = 0; pass < (directionAffinity ? 2 : 1); ++pass) {
        for (std::size_t i = 0; i < orientations.size(); ++i) {
            auto const& orientation = *orientations[i];
            if (directionAffinity &&
                (orientation.directionAffinity == directionAffinity) != (pass == 0))
                continue;
            auto placement = orientation.placement_valid(world, position);
            if (!placement)
                return std::unexpected(std::move(placement.error()));
            if (!*placement)
                continue;
            auto anchored = orientation.anchors_valid(world, position);
            if (!anchored)
                return std::unexpected(std::move(anchored.error()));
            if (*anchored)
                return i;
        }
    }
    return npos;
}

std::expected<Json, StarException>
ObjectDatabase::parse_touch_damage(Assets const& assets, String const& path, Json const& config) {
    auto touchDamageResult = config.get("touchDamage", Json());
    if (!touchDamageResult)
        return std::unexpected(std::move(touchDamageResult.error()));
    auto touchDamage = std::move(*touchDamageResult);
    if (touchDamage.is_type(Json::Type::String)) {
        auto damagePathResult = touchDamage.to_string();
        if (!damagePathResult)
            return std::unexpected(std::move(damagePathResult.error()));
        auto damagePath = AssetPath::relative_to(path, std::move(*damagePathResult));
        auto damage = assets.json(damagePath);
        if (!damage)
            return std::unexpected(assets.with_asset_context(std::move(damage.error()), damagePath,
                                                             "Loading object touch damage"));
        return damage;
    }
    return touchDamage;
}

namespace {

std::expected<StringMap<String>, StarException>
orientation_image_keys(Json const& orientation, Json const& base,
                       std::same_as<Json> auto const&... overrides) {
    auto colorConfig = orientation.get("color", "default");
    if (!colorConfig)
        return std::unexpected(std::move(colorConfig.error()));
    auto color = colorConfig->to_string();
    if (!color)
        return std::unexpected(std::move(color.error()));
    StringMap<String> keys;
    keys.set("color", std::move(*color));
    auto merged = json_merge_query_def("imageKeys", JsonObject(), base, orientation, overrides...);
    if (!merged)
        return std::unexpected(std::move(merged.error()));
    auto entries = merged->iterate_object();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    for (auto const& [key, entry] : *entries) {
        auto value = entry.to_string();
        if (!value)
            return std::unexpected(std::move(value.error()));
        keys.set(key, std::move(*value));
    }
    return keys;
}

std::expected<void, StarException>
read_particle_emitters(Root& root, String const& path, Json const& config,
                       List<ObjectOrientation::ParticleEmissionEntry>& emitters) {
    auto single = config.find("particleEmitter");
    if (!single)
        return std::unexpected(std::move(single.error()));
    if (*single) {
        auto emitter = ObjectOrientation::parse_particle_emitter(root, path, (*single)->get());
        if (!emitter)
            return std::unexpected(std::move(emitter.error()));
        emitters.push_back(std::move(*emitter));
    }
    auto multiple = config.opt("particleEmitters");
    if (!multiple)
        return std::unexpected(std::move(multiple.error()));
    if (*multiple) {
        auto entries = (*multiple)->iterate_array();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        for (auto const& entry : *entries) {
            auto emitter = ObjectOrientation::parse_particle_emitter(root, path, entry);
            if (!emitter)
                return std::unexpected(std::move(emitter.error()));
            emitters.push_back(std::move(*emitter));
        }
    }
    return {};
}

}  // namespace

std::expected<List<std::shared_ptr<ObjectOrientation>>, StarException>
ObjectDatabase::parse_orientations(Root& root, String const& path, Json const& configList,
                                   Json const& baseConfig, bool loadEmitters) {
    auto view = root.content().snapshot<MaterialDatabase, ImageMetadataDatabase>();
    if (!view)
        return std::unexpected(std::move(view.error()));
    auto binding = view->bind();
    return parse_orientations_impl_(root,
                                    {view->assets(), view->get<MaterialDatabase>().get(),
                                     view->get<ImageMetadataDatabase>().get()},
                                    path, configList, baseConfig, loadEmitters);
}

std::expected<List<std::shared_ptr<ObjectOrientation>>, StarException>
ObjectDatabase::parse_orientations_impl_(Root& root, OrientationInputs const& inputs,
                                         String const& path, Json const& configList,
                                         Json const& baseConfig, bool loadEmitters) {
    List<std::shared_ptr<ObjectOrientation>> res;
    auto sourceConfigs = configList.array_ptr();
    if (!sourceConfigs)
        return std::unexpected(std::move(sourceConfigs.error()));
    auto const& configs = **sourceConfigs;
    // Reject malformed entries before parsing any orientation-specific fields.
    std::size_t legacyCount = 0;
    for (auto const& entry : configs) {
        auto object = entry.object_ptr();
        if (!object)
            return std::unexpected(std::move(object.error()));
        legacyCount += (*object)->contains("dualImage") || (*object)->contains("leftImage");
    }
    JsonArray expanded;
    if (legacyCount) {
        expanded.reserve(configs.size() + legacyCount);
        for (auto const& entry : configs) {
            auto const& object = **entry.object_ptr();
            auto dual = object.find("dualImage");
            auto left = dual != object.end() ? dual : object.find("leftImage");
            if (left == object.end()) {
                expanded.emplace_back(entry);
                continue;
            }
            JsonObject leftConfig = object;
            leftConfig["image"] = left->second;
            if (dual != object.end())
                leftConfig["flipImages"] = true;
            leftConfig["direction"] = "left";
            expanded.emplace_back(std::move(leftConfig));
            JsonObject rightConfig = object;
            rightConfig["image"] = dual != object.end() ? dual->second : object.value("rightImage");
            rightConfig["direction"] = "right";
            expanded.emplace_back(std::move(rightConfig));
        }
    }
    auto const& orderedConfigs = legacyCount ? expanded : configs;
    res.reserve(orderedConfigs.size());
    for (auto const& orientationSettings : orderedConfigs) {
        auto orientation = std::make_shared<ObjectOrientation>();
        orientation->config = orientationSettings;
        if (auto containsResult = orientationSettings.contains("imageLayers"); !containsResult)
            return std::unexpected(std::move(containsResult.error()));
        else if (*containsResult) {
            auto layersResult = orientationSettings.get_array("imageLayers");
            if (!layersResult)
                return std::unexpected(std::move(layersResult.error()));
            auto layers = std::move(*layersResult);
            for (Json layer : layers) {
                auto imageResult = layer.opt("image");
                if (!imageResult)
                    return std::unexpected(std::move(imageResult.error()));
                auto image = std::move(*imageResult);
                if (image) {
                    auto imageNameResult = image->to_string();
                    if (!imageNameResult)
                        return std::unexpected(std::move(imageNameResult.error()));
                    auto imageName = std::move(*imageNameResult);
                    auto resolvedLayerResult =
                        layer.set("image", AssetPath::relative_to(path, imageName));
                    if (!resolvedLayerResult)
                        return std::unexpected(std::move(resolvedLayerResult.error()));
                    auto resolvedLayer = std::move(*resolvedLayerResult);
                    layer = std::move(resolvedLayer);
                }
                auto centeredResult = layer.get_bool("centered", false);
                if (!centeredResult)
                    return std::unexpected(std::move(centeredResult.error()));
                auto centered = std::move(*centeredResult);
                auto drawableConfigResult = layer.set("centered", centered);
                if (!drawableConfigResult)
                    return std::unexpected(std::move(drawableConfigResult.error()));
                auto drawableConfig = std::move(*drawableConfigResult);
                auto drawableResult = Drawable::create(inputs.images, drawableConfig);
                if (!drawableResult)
                    return std::unexpected(std::move(drawableResult.error()));
                auto drawable = std::move(*drawableResult);
                drawable.scale(1.0f / TILE_PIXELS);
                orientation->imageLayers.push_back(std::move(drawable));
            }
        } else {
            auto imageResult = orientationSettings.get_string("image");
            if (!imageResult)
                return std::unexpected(std::move(imageResult.error()));
            auto image = std::move(*imageResult);
            auto drawableResult =
                Drawable::make_image(inputs.images, AssetPath::relative_to(path, image),
                                     1.0 / TILE_PIXELS, false, {});
            if (!drawableResult)
                return std::unexpected(std::move(drawableResult.error()));
            auto drawable = std::move(*drawableResult);
            auto fullbrightResult = orientationSettings.get_bool("fullbright", false);
            if (!fullbrightResult)
                return std::unexpected(std::move(fullbrightResult.error()));
            auto fullbright = std::move(*fullbrightResult);
            drawable.fullbright = fullbright;
            orientation->imageLayers.push_back(std::move(drawable));
        }
        auto renderLayerNameResult = orientationSettings.get_string("renderLayer", "Object");
        if (!renderLayerNameResult)
            return std::unexpected(std::move(renderLayerNameResult.error()));
        auto renderLayerName = std::move(*renderLayerNameResult);
        auto renderLayerResult = parse_render_layer(renderLayerName);
        if (!renderLayerResult)
            return std::unexpected(std::move(renderLayerResult.error()));
        auto renderLayer = std::move(*renderLayerResult);
        orientation->renderLayer = std::move(renderLayer);
        auto flipImagesResult = orientationSettings.get_bool("flipImages", false);
        if (!flipImagesResult)
            return std::unexpected(std::move(flipImagesResult.error()));
        auto flipImages = std::move(*flipImagesResult);
        orientation->flipImages = std::move(flipImages);
        auto imagePositionConfigResult = orientationSettings.get_array("imagePosition", {0, 0});
        if (!imagePositionConfigResult)
            return std::unexpected(std::move(imagePositionConfigResult.error()));
        auto imagePositionConfig = std::move(*imagePositionConfigResult);
        auto imagePositionResult = json_to_vec2f(imagePositionConfig);
        if (!imagePositionResult)
            return std::unexpected(std::move(imagePositionResult.error()));
        auto imagePosition = std::move(*imagePositionResult);
        orientation->imagePosition = imagePosition / TILE_PIXELS;
        auto frames = orientationSettings.get_double("frames", 1.0);
        if (!frames)
            return std::unexpected(
                std::move(frames.error()).with_context("Reading object orientation frames"));
        if (!is_finite(*frames) || *frames < 1 || *frames > std::numeric_limits<int>::max() ||
            *frames != std::trunc(*frames))
            return std::unexpected(
                ObjectException::
                    format("Object '{}' orientation {} frames must be an integer in [1, {}]", path,
                           res.size(), std::numeric_limits<int>::max()));
        orientation->frames = static_cast<int>(*frames);
        auto cycle = orientationSettings.get_double("animationCycle", 1.0);
        if (!cycle)
            return std::unexpected(
                std::move(cycle.error()).with_context("Reading object orientation animationCycle"));
        auto checkedCycle = checked_animation_cycle(*cycle);
        if (!checkedCycle)
            return std::unexpected(
                ObjectException::format("Object '{}' orientation {} animationCycle must be finite "
                                        "as a float",
                                        path, res.size()));
        orientation->animationCycle = *checkedCycle;
        if (auto containsResult = orientationSettings.contains("spaces"); !containsResult)
            return std::unexpected(std::move(containsResult.error()));
        else if (*containsResult) {
            auto spacesResult = orientationSettings.get_array("spaces");
            if (!spacesResult)
                return std::unexpected(std::move(spacesResult.error()));
            auto spaces = std::move(*spacesResult);
            for (auto const& space : spaces) {
                auto parsedSpaceResult = json_to_vec2i(space);
                if (!parsedSpaceResult)
                    return std::unexpected(std::move(parsedSpaceResult.error()));
                auto parsedSpace = std::move(*parsedSpaceResult);
                orientation->spaces.push_back(parsedSpace);
            }
        } else {
            orientation->spaces = {{0, 0}};
        }
        if (auto containsResult = orientationSettings.contains("spaceScan"); !containsResult)
            return std::unexpected(std::move(containsResult.error()));
        else if (*containsResult) {
            auto spaceScanSpaces = Set<Vec2I>::from(orientation->spaces);
            auto imageKeys = orientation_image_keys(orientationSettings, baseConfig);
            if (!imageKeys)
                return std::unexpected(std::move(imageKeys.error()));
            for (auto const& layer : orientation->imageLayers) {
                if (layer.is_image()) {
                    auto image = AssetPath::join(layer.image_part().image)
                                     .replace_tags(*imageKeys, true, "default");
                    auto thresholdResult = orientationSettings.get_double("spaceScan");
                    if (!thresholdResult)
                        return std::unexpected(std::move(thresholdResult.error()));
                    auto threshold = std::move(*thresholdResult);
                    auto scannedResult =
                        inputs.images
                            .image_spaces(image,
                                          imagePosition +
                                              (layer.position +
                                               layer.image_part().transformation.transform_point(
                                                   Vec2F())) *
                                                  TILE_PIXELS,
                                          threshold, orientation->flipImages);
                    if (!scannedResult)
                        return std::unexpected(std::move(scannedResult.error()));
                    auto scanned = std::move(*scannedResult);
                    spaceScanSpaces.insert_range(scanned);
                }
            }
            orientation->spaces = spaceScanSpaces.values();
        }
        orientation->boundBox = RectI::bound_box_of_points(orientation->spaces);
        auto metaBoxResult = orientationSettings.opt("metaBoundBox");
        if (!metaBoxResult)
            return std::unexpected(std::move(metaBoxResult.error()));
        auto metaBox = std::move(*metaBoxResult);
        if (metaBox) {
            auto metaBoundBoxResult = json_to_rectf(*metaBox);
            if (!metaBoundBoxResult)
                return std::unexpected(std::move(metaBoundBoxResult.error()));
            auto metaBoundBox = std::move(*metaBoundBoxResult);
            orientation->metaBoundBox = std::move(metaBoundBox);
        }
        auto tilledResult = orientationSettings.get_bool("requireTilledAnchors", false);
        if (!tilledResult)
            return std::unexpected(std::move(tilledResult.error()));
        auto tilled = std::move(*tilledResult);
        auto soilResult = orientationSettings.get_bool("requireSoilAnchors", false);
        if (!soilResult)
            return std::unexpected(std::move(soilResult.error()));
        auto soil = std::move(*soilResult);
        std::optional<MaterialId> anchorMaterial;
        auto anchorMaterialNameResult = orientationSettings.opt_string("anchorMaterial");
        if (!anchorMaterialNameResult)
            return std::unexpected(std::move(anchorMaterialNameResult.error()));
        auto anchorMaterialName = std::move(*anchorMaterialNameResult);
        if (anchorMaterialName) {
            auto materialResult = inputs.materials.material_id(*anchorMaterialName);
            if (!materialResult)
                return std::unexpected(std::move(materialResult.error()));
            auto material = std::move(*materialResult);
            anchorMaterial = material;
        }
        auto anchorsResult = orientationSettings.get_array("anchors", JsonArray());
        if (!anchorsResult)
            return std::unexpected(std::move(anchorsResult.error()));
        auto anchors = std::move(*anchorsResult);
        for (auto const& type : anchors) {
            auto anchorTypeResult = type.to_string();
            if (!anchorTypeResult)
                return std::unexpected(std::move(anchorTypeResult.error()));
            auto anchorType = std::move(*anchorTypeResult);
            if (anchorType == "left") {
                for (auto space : orientation->spaces) {
                    if (space[0] == orientation->boundBox.x_min())
                        orientation->anchors.push_back({TileLayer::Foreground, space + Vec2I(-1, 0),
                                                        tilled, soil, anchorMaterial});
                }
            } else if (anchorType == "bottom") {
                for (auto space : orientation->spaces) {
                    if (space[1] == orientation->boundBox.y_min())
                        orientation->anchors.push_back({TileLayer::Foreground, space + Vec2I(0, -1),
                                                        tilled, soil, anchorMaterial});
                }
            } else if (anchorType == "right") {
                for (auto space : orientation->spaces) {
                    if (space[0] == orientation->boundBox.x_max())
                        orientation->anchors.push_back({TileLayer::Foreground, space + Vec2I(1, 0),
                                                        tilled, soil, anchorMaterial});
                }
            } else if (anchorType == "top") {
                for (auto space : orientation->spaces) {
                    if (space[1] == orientation->boundBox.y_max())
                        orientation->anchors.push_back({TileLayer::Foreground, space + Vec2I(0, 1),
                                                        tilled, soil, anchorMaterial});
                }
            } else if (anchorType == "background") {
                for (auto space : orientation->spaces)
                    orientation->anchors.push_back(
                        {TileLayer::Background, space, tilled, soil, anchorMaterial});
            } else {
                return std::unexpected(
                    ObjectException::format("Unknown anchor type: {}", anchorType));
            }
        }
        auto bgAnchorsResult = orientationSettings.get_array("bgAnchors", JsonArray());
        if (!bgAnchorsResult)
            return std::unexpected(std::move(bgAnchorsResult.error()));
        auto bgAnchors = std::move(*bgAnchorsResult);
        for (auto const& anchor : bgAnchors) {
            auto positionResult = json_to_vec2i(anchor);
            if (!positionResult)
                return std::unexpected(std::move(positionResult.error()));
            auto position = std::move(*positionResult);
            orientation->anchors.push_back(
                {TileLayer::Background, position, tilled, soil, anchorMaterial});
        }
        auto fgAnchorsResult = orientationSettings.get_array("fgAnchors", JsonArray());
        if (!fgAnchorsResult)
            return std::unexpected(std::move(fgAnchorsResult.error()));
        auto fgAnchors = std::move(*fgAnchorsResult);
        for (auto const& anchor : fgAnchors) {
            auto positionResult = json_to_vec2i(anchor);
            if (!positionResult)
                return std::unexpected(std::move(positionResult.error()));
            auto position = std::move(*positionResult);
            orientation->anchors.push_back(
                {TileLayer::Foreground, position, tilled, soil, anchorMaterial});
        }
        auto anchorAnyResult = orientationSettings.get_bool("anchorAny", false);
        if (!anchorAnyResult)
            return std::unexpected(std::move(anchorAnyResult.error()));
        auto anchorAny = std::move(*anchorAnyResult);
        orientation->anchorAny = std::move(anchorAny);
        if (auto containsResult = orientationSettings.contains("direction"); !containsResult)
            return std::unexpected(std::move(containsResult.error()));
        else if (*containsResult) {
            auto directionResult = orientationSettings.get_string("direction", "left");
            if (!directionResult)
                return std::unexpected(std::move(directionResult.error()));
            auto direction = std::move(*directionResult);
            auto affinityResult = enum_value<DIRECTION_NAMES>(direction);
            if (!affinityResult)
                return std::unexpected(std::move(affinityResult.error()));
            orientation->directionAffinity = *affinityResult;
        }
        auto collisionTypeResult = orientationSettings.get_string("collision", "none");
        if (!collisionTypeResult)
            return std::unexpected(std::move(collisionTypeResult.error()));
        auto collisionType = std::move(*collisionTypeResult);
        if (auto containsResult = orientationSettings.contains("materialSpaces"); !containsResult)
            return std::unexpected(std::move(containsResult.error()));
        else if (*containsResult) {
            auto materialSpacesResult = orientationSettings.get_array("materialSpaces");
            if (!materialSpacesResult)
                return std::unexpected(std::move(materialSpacesResult.error()));
            auto materialSpaces = std::move(*materialSpacesResult);
            for (auto const& space : materialSpaces) {
                auto materialNameResult = space.get_string(1);
                if (!materialNameResult)
                    return std::unexpected(std::move(materialNameResult.error()));
                auto materialName = std::move(*materialNameResult);
                auto spaceConfigResult = space.get(0);
                if (!spaceConfigResult)
                    return std::unexpected(std::move(spaceConfigResult.error()));
                auto spaceConfig = std::move(*spaceConfigResult);
                auto spacePositionResult = json_to_vec2i(spaceConfig);
                if (!spacePositionResult)
                    return std::unexpected(std::move(spacePositionResult.error()));
                auto spacePosition = std::move(*spacePositionResult);
                auto materialResult = inputs.materials.material_id(materialName);
                if (!materialResult)
                    return std::unexpected(std::move(materialResult.error()));
                auto material = std::move(*materialResult);
                orientation->materialSpaces.push_back({spacePosition, material});
            }
        } else if (collisionType == "solid" || collisionType == "platform") {
            auto material =
                collisionType == "solid" ? OBJECT_SOLID_MATERIAL_ID : OBJECT_PLATFORM_MATERIAL_ID;
            if (auto containsResult = orientationSettings.contains("collisionSpaces");
                !containsResult)
                return std::unexpected(std::move(containsResult.error()));
            else if (*containsResult) {
                auto collisionSpacesResult = orientationSettings.get_array("collisionSpaces");
                if (!collisionSpacesResult)
                    return std::unexpected(std::move(collisionSpacesResult.error()));
                auto collisionSpaces = std::move(*collisionSpacesResult);
                for (auto const& space : collisionSpaces) {
                    auto spacePositionResult = json_to_vec2i(space);
                    if (!spacePositionResult)
                        return std::unexpected(std::move(spacePositionResult.error()));
                    auto spacePosition = std::move(*spacePositionResult);
                    orientation->materialSpaces.push_back({spacePosition, material});
                }
            } else {
                for (auto const& space : orientation->spaces) {
                    if (collisionType == "solid" || space[1] == orientation->boundBox.y_max())
                        orientation->materialSpaces.push_back({space, material});
                }
            }
        }
        if (auto containsResult = orientationSettings.contains("interactiveSpaces");
            !containsResult)
            return std::unexpected(std::move(containsResult.error()));
        else if (*containsResult) {
            auto interactiveSpacesResult = orientationSettings.get_array("interactiveSpaces");
            if (!interactiveSpacesResult)
                return std::unexpected(std::move(interactiveSpacesResult.error()));
            auto interactiveSpaces = std::move(*interactiveSpacesResult);
            List<Vec2I> parsedSpaces;
            for (auto const& space : interactiveSpaces) {
                auto positionResult = json_to_vec2i(space);
                if (!positionResult)
                    return std::unexpected(std::move(positionResult.error()));
                auto position = std::move(*positionResult);
                parsedSpaces.push_back(position);
            }
            orientation->interactiveSpaces = std::move(parsedSpaces);
        }
        auto lightPositionConfigResult = orientationSettings.get_array("lightPosition", {0, 0});
        if (!lightPositionConfigResult)
            return std::unexpected(std::move(lightPositionConfigResult.error()));
        auto lightPositionConfig = std::move(*lightPositionConfigResult);
        auto lightPositionResult = json_to_vec2f(lightPositionConfig);
        if (!lightPositionResult)
            return std::unexpected(std::move(lightPositionResult.error()));
        auto lightPosition = std::move(*lightPositionResult);
        orientation->lightPosition = std::move(lightPosition);
        auto beamAngle = orientationSettings.get_float("beamAngle", 0.0f);
        if (!beamAngle)
            return std::unexpected(std::move(beamAngle.error()));
        orientation->beamAngle = *beamAngle * constants::DEGREES_TO_RADIANS;
        // Placement only needs the effective geometry. In particular, parsing an
        // animated emitter there would consume the gameplay random stream.
        if (loadEmitters) {
            auto emitters = read_particle_emitters(root, path, orientationSettings,
                                                   orientation->particleEmitters);
            if (!emitters)
                return std::unexpected(
                    std::move(emitters.error())
                        .with_context(Star::format("Reading object '{}' orientation {} emitters",
                                                   path, res.size())));
        }
        auto areaResult = orientationSettings.opt("statusEffectArea");
        if (!areaResult)
            return std::unexpected(std::move(areaResult.error()));
        auto area = std::move(*areaResult);
        if (area) {
            auto statusEffectAreaResult = json_to_polyf(*area);
            if (!statusEffectAreaResult)
                return std::unexpected(std::move(statusEffectAreaResult.error()));
            auto statusEffectArea = std::move(*statusEffectAreaResult);
            orientation->statusEffectArea = std::move(statusEffectArea);
        }
        auto touchDamageConfigResult = parse_touch_damage(inputs.assets, path, orientationSettings);
        if (!touchDamageConfigResult)
            return std::unexpected(std::move(touchDamageConfigResult.error()));
        auto touchDamageConfig = std::move(*touchDamageConfigResult);
        orientation->touchDamageConfig = std::move(touchDamageConfig);
        res.push_back(std::move(orientation));
    }
    return res;
}

ObjectDatabase::ObjectDatabase(ConstructionKey, std::shared_ptr<Assets const> assets, Root& root)
    : assets_(std::move(assets)),
      root_(root),
      configCache_(root.presentation_random()) {}

std::expected<std::shared_ptr<ObjectDatabase>, StarException>
ObjectDatabase::create(ResourceInputs<ObjectDatabase> const& inputs, Root& root) {
    auto const& assets = inputs.get<Assets>();
    auto database =
        std::make_shared<ObjectDatabase>(ConstructionKey{}, inputs.owner<Assets>(), root);
    auto rebuilder = Rebuilder::create(assets, root, "object");
    if (!rebuilder)
        return std::unexpected(std::move(rebuilder.error()));
    database->rebuilder_ = std::move(*rebuilder);
    auto files = assets.scan_extension("object");
    if (!files)
        return std::unexpected(std::move(files.error()));
    auto queued = assets.queue_jsons(files->get());
    if (!queued)
        return std::unexpected(std::move(queued.error()));
    for (auto const& entry : files->get()) {
        auto const& file = entry.string();
        auto name = [&]() -> std::expected<String, StarException> {
            auto config = assets.json(file);
            if (!config)
                return std::unexpected(std::move(config.error()));
            return config->get_string("objectName");
        }();
        if (!name) {
            auto logged =
                root.logger().error_exception(Star::format("Error loading object file {}", file),
                                              ExceptionDiagnostic(
                                                  assets.with_asset_context(std::move(name.error()),
                                                                            file,
                                                                            "Loading object")));
            if (!logged)
                return std::unexpected(std::move(logged.error()));
        } else if (database->paths_.contains(*name)) {
            auto error =
                assets.with_asset_context(ObjectException::
                                              format("Object {} defined twice, second time from {}",
                                                     *name, file),
                                          file, "Loading object");
            auto logged =
                root.logger().error_exception("Error loading object", ExceptionDiagnostic(error));
            if (!logged)
                return std::unexpected(std::move(logged.error()));
        } else {
            database->paths_[*name] = file;
        }
    }
    return database;
}

void ObjectDatabase::cleanup() {
    std::lock_guard locker(cacheMutex_);
    configCache_.cleanup([](String const&, std::shared_ptr<ObjectConfig> const& config) {
        return config.use_count() != 1;
    });
}

StringList ObjectDatabase::all_objects() const {
    return paths_.keys();
}

bool ObjectDatabase::is_object(String const& objectName) const {
    return paths_.contains(objectName);
}

std::expected<std::shared_ptr<ObjectConfig>, StarException>
ObjectDatabase::get_config(String const& objectName) const {
    return get_config_(objectName, {});
}

std::expected<std::shared_ptr<ObjectConfig>, StarException>
ObjectDatabase::get_config_(String const& objectName,
                            std::optional<OrientationInputs> const& inputs) const {
    std::unique_lock lock(cacheMutex_);
    for (;;) {
        auto cached = configCache_.find_ref(objectName);
        if (!cached)
            return std::unexpected(std::move(cached.error()));
        if (*cached)
            return (*cached)->get();

        if (auto pending = configLoads_.find_ref(objectName)) {
            auto load = pending->get();
            load->completed.wait(lock, [&] { return load->finished; });
            continue;
        }

        auto path = paths_.find_ref(objectName);
        if (!path)
            return std::unexpected(
                ObjectException::format("No such object named '{}'", objectName));
        auto load = std::make_shared<ConfigLoad>();
        configLoads_.set(objectName, load);
        auto finish = make_scope_exit([&] {
            if (!lock.owns_lock())
                lock.lock();
            configLoads_.remove(objectName);
            load->finished = true;
            lock.unlock();
            load->completed.notify_all();
        });
        // Serialize only producers for this name. Asset and Root dependencies can
        // block, and are not entered while holding the cache mutex.
        lock.unlock();
        auto reads = root_.content().observe(*this);
        if (inputs) {
            reads.depends_on<MaterialDatabase>();
            reads.depends_on<ImageMetadataDatabase>();
        }
        auto parsed = read_config_(path->get(), inputs);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        lock.lock();
        auto result =
            configCache_.get(objectName, [&](String const&) { return std::move(*parsed); });
        if (!result)
            return std::unexpected(std::move(result.error()));
        return result->get();
    }
}

std::expected<std::shared_ptr<List<std::shared_ptr<ObjectOrientation>> const>, StarException>
ObjectDatabase::get_orientations(String const& objectName) const {
    auto config = get_config(objectName);
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto const& orientations = (*config)->orientations;
    return std::shared_ptr<List<std::shared_ptr<ObjectOrientation>> const>(std::move(*config),
                                                                           std::addressof(
                                                                               orientations));
}

std::expected<std::shared_ptr<Object>, StarException>
ObjectDatabase::create_object(String const& objectName, Json const& parameters) const {
    auto config = get_config(objectName);
    if (!config)
        return std::unexpected(std::move(config.error()));
    return construct_object_(*config, parameters);
}

std::expected<std::shared_ptr<Object>, StarException>
ObjectDatabase::construct_object_(std::shared_ptr<ObjectConfig const> const& config,
                                  Json const& parameters) const {
    auto created = [&]() -> std::expected<std::shared_ptr<Object>, StarException> {
        auto const& type = config->type;
        if (type == "object")
            return Object::create(root_, config, parameters);
        if (type == "loungeable")
            return LoungeableObject::create(root_, config, parameters);
        if (type == "container")
            return ContainerObject::create(root_, config, parameters);
        if (type == "farmable")
            return FarmableObject::create(root_, config, parameters);
        if (type == "teleporter")
            return TeleporterObject::create(root_, config, parameters);
        if (type == "physics")
            return PhysicsObject::create(root_, config, parameters);
        return std::unexpected(
            ObjectException::format("Unknown objectType '{}' constructing object '{}'", type,
                                    config->name));
    }();
    if (!created) {
        return std::unexpected(assets_->with_asset_context(std::move(created.error()), config->path,
                                                           "Constructing object"));
    }
    return created;
}

std::expected<std::shared_ptr<Object>, StarException>
ObjectDatabase::disk_load_object(Json const& diskStore) const {
    auto originalName = diskStore.get_string("name");
    if (!originalName)
        return std::unexpected(std::move(originalName.error()));
    auto originalParams = diskStore.get("parameters");
    if (!originalParams)
        return std::unexpected(std::move(originalParams.error()));
    Json newStore = diskStore;
    std::shared_ptr<Object> object;
    auto attempt = [&, &database = *this](Json const& store) -> std::expected<void, StarException> {
        auto name = store.get_string("name");
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto parameters = store.get("parameters");
        if (!parameters)
            return std::unexpected(std::move(parameters.error()));
        auto candidate = database.create_object(*name, *parameters);
        if (!candidate)
            return std::unexpected(std::move(candidate.error()));
        auto loaded = (*candidate)->read_stored_data(store);
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        auto state = (*candidate)->set_net_states();
        if (!state)
            return std::unexpected(std::move(state.error()));
        object = std::move(*candidate);
        return {};
    };
    auto loaded = [&]() -> std::expected<void, StarException> {
        if (*originalName == "perfectlygenericitem") {
            auto stored = originalParams->find("genericItemStorage");
            if (!stored)
                // Keep the non-object diagnostic seen by recovery handlers.
                return std::unexpected(JsonException("contains() called on improper json type"));
            if (*stored)
                newStore = (*stored)->get();
        }
        return attempt(newStore);
    }();
    if (loaded)
        return object;
    auto originalError = std::move(loaded.error());
    auto rebuilt = rebuilder_->rebuild(newStore, originalError, attempt);
    if (!rebuilt)
        return std::unexpected(std::move(rebuilt.error()));
    if (*rebuilt)
        return object;
    if (root_.logger().loggable(LogLevel::Debug)) {
        auto storedText = diskStore.repr();
        if (!storedText)
            return std::unexpected(std::move(storedText.error()));
        if (auto details = root_.logger().debug("Object disk store: {}", *storedText); !details)
            return std::unexpected(std::move(details.error()));
    }
    if (*originalName == "perfectlygenericitem") {
        auto logged =
            root_.logger().error_exception(Star::format("Could not re-instantiate object '{}'",
                                                        *originalName),
                                           ExceptionDiagnostic(originalError));
        if (!logged)
            return std::unexpected(std::move(logged.error()));
        return create_object(*originalName, *originalParams);
    }
    auto logged = root_.logger().error_exception(Star::format("Could not instantiate object '{}'",
                                                              *originalName),
                                                 ExceptionDiagnostic(originalError));
    if (!logged)
        return std::unexpected(std::move(logged.error()));
    return create_object("perfectlygenericitem",
                         JsonObject{{"genericItemStorage", diskStore},
                                    {"shortdescription", *originalName},
                                    {"description",
                                     "Reinstall the parent mod to return this item to normal"}});
}

std::expected<std::shared_ptr<Object>, StarException>
ObjectDatabase::net_load_object(ByteArray const& netStore, NetCompatibilityRules rules) const {
    DataStreamReader ds(netStore.span());
    ds.set_stream_compatibility_version(rules);
    auto name = ds.read<String>();
    if (!name)
        return std::unexpected(std::move(name.error()));
    auto parameters = ds.read<Json>();
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    return create_object(*name, *parameters);
}

namespace {

std::optional<std::reference_wrapper<Json const>>
custom_orientation_overrides(Json const& parameters) {
    if (parameters.is_type(Json::Type::Object)) {
        auto custom = parameters.find("customOrientations");
        if (*custom && (*custom)->get().is_type(Json::Type::Array))
            return *custom;
    }
    return {};
}

}  // namespace

std::expected<std::optional<List<std::shared_ptr<ObjectOrientation>>>, StarException>
ObjectDatabase::parse_custom_orientations_(Root& root, ObjectConfig const& config,
                                           Json const& parameters, bool loadEmitters) {
    auto overrides = custom_orientation_overrides(parameters);
    if (!overrides)
        return std::nullopt;
    auto base = config.config.get_array("orientations");
    if (!base)
        return std::unexpected(std::move(base.error()));
    auto overridesArray = overrides->get().array_ptr();
    if (!overridesArray)
        return std::unexpected(std::move(overridesArray.error()));
    auto const& entries = **overridesArray;
    if (entries.size() > base->size())
        base->resize(entries.size());
    for (std::size_t i = 0; i < entries.size(); ++i)
        (*base)[i] = json_merge_nulling((*base)[i], entries[i]);
    auto parsed =
        parse_orientations(root, config.path, Json(std::move(*base)), config.config, loadEmitters);
    if (!parsed)
        return std::unexpected(std::move(parsed.error()));
    return std::optional(std::move(*parsed));
}

std::expected<bool, StarException>
ObjectDatabase::can_place_object(World const& world, Vec2I const& position,
                                 String const& objectName, Json const& parameters,
                                 std::optional<Direction> directionAffinity) const {
    auto config = get_config(objectName);
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto custom = parse_custom_orientations_(root_, **config, parameters, false);
    if (!custom)
        return std::unexpected(std::move(custom.error()));
    auto const& orientations = *custom ? **custom : (*config)->orientations;
    auto index =
        ObjectConfig::find_valid_orientation(orientations, world, world.geometry().xwrap(position),
                                             directionAffinity);
    if (!index)
        return std::unexpected(std::move(index.error()));
    return *index != npos;
}

std::expected<std::shared_ptr<Object>, StarException>
ObjectDatabase::create_for_placement(World const& world, String const& objectName,
                                     Vec2I const& position, Direction direction,
                                     Json const& parameters) const {
    auto config = get_config(objectName);
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto wrapped = world.geometry().xwrap(position);
    auto findOrientation = [&](std::span<std::shared_ptr<ObjectOrientation> const> orientations) {
        return ObjectConfig::find_valid_orientation(orientations, world, wrapped, direction);
    };
    auto custom = custom_orientation_overrides(parameters);
    if (!custom) {
        // Avoid constructing an object for a rejected ordinary placement.
        auto index = findOrientation((*config)->orientations);
        if (!index)
            return std::unexpected(std::move(index.error()));
        if (*index == npos)
            return std::shared_ptr<Object>{};
    }
    auto object = construct_object_(*config, parameters);
    if (!object)
        return std::unexpected(std::move(object.error()));
    if (custom) {
        // Reuse the parsed instance orientations; reparsing may resample animated particle definitions.
        auto index = findOrientation((*object)->get_orientations_());
        if (!index)
            return std::unexpected(std::move(index.error()));
        if (*index == npos)
            return std::shared_ptr<Object>{};
    }
    auto positioned = (*object)->set_tile_position(wrapped);
    if (!positioned)
        return std::unexpected(std::move(positioned.error()));
    (*object)->set_direction(direction);
    return std::move(*object);
}

namespace {

std::expected<void, StarException> read_object_damage_team(Json const& config,
                                                           EntityDamageTeam& team) {
    auto present = config.contains("damageTeam");
    if (!present)
        return std::unexpected(std::move(present.error()));
    if (!*present)
        return {};
    auto damageTeam = config.get("damageTeam");
    if (!damageTeam)
        return std::unexpected(std::move(damageTeam.error()));
    auto type = damageTeam->get_string("type", "environment")
                    .and_then([](String const& name) -> std::expected<TeamType, StarException> {
                        return enum_value<TEAM_TYPE_NAMES>(name);
                    });
    if (!type)
        return std::unexpected(std::move(type.error()));
    team.type = *type;
    auto number = damageTeam->get_uint("team", 0);
    if (!number)
        return std::unexpected(std::move(number.error()));
    team.team = *number;
    return {};
}

std::expected<void, StarException> read_object_lighting(RandomService& random, Json const& config,
                                                        ObjectConfig& object) {
    auto singleColor = config.contains("lightColor");
    if (!singleColor)
        return std::unexpected(std::move(singleColor.error()));
    if (*singleColor) {
        auto color = config.get("lightColor").and_then(json_to_color);
        if (!color)
            return std::unexpected(std::move(color.error()));
        object.lightColors["default"] = *color;
    } else {
        auto multipleColors = config.contains("lightColors");
        if (!multipleColors)
            return std::unexpected(std::move(multipleColors.error()));
        if (*multipleColors) {
            auto colors = config.get_object("lightColors");
            if (!colors)
                return std::unexpected(std::move(colors.error()));
            for (auto const& [name, value] : *colors) {
                auto color = json_to_color(value);
                if (!color)
                    return std::unexpected(std::move(color.error()));
                object.lightColors[name] = *color;
            }
        }
    }
    auto type = parse_light_type(config);
    if (!type)
        return std::unexpected(std::move(type.error()));
    object.lightType = *type;
    auto pointBeam = config.get_float("pointBeam", 0.0f);
    if (!pointBeam)
        return std::unexpected(std::move(pointBeam.error()));
    object.pointBeam = *pointBeam;
    auto ambience = config.get_float("beamAmbience", 0.0f);
    if (!ambience)
        return std::unexpected(std::move(ambience.error()));
    object.beamAmbience = *ambience;
    auto flickering = config.contains("flickerPeriod");
    if (!flickering)
        return std::unexpected(std::move(flickering.error()));
    if (*flickering) {
        auto period = config.get_float("flickerPeriod");
        if (!period)
            return std::unexpected(std::move(period.error()));
        auto minimum = config.get_float("flickerMinIntensity", 0.0);
        if (!minimum)
            return std::unexpected(std::move(minimum.error()));
        auto maximum = config.get_float("flickerMaxIntensity", 0.0);
        if (!maximum)
            return std::unexpected(std::move(maximum.error()));
        auto periodVariance = config.get_float("flickerPeriodVariance", 0.0);
        if (!periodVariance)
            return std::unexpected(std::move(periodVariance.error()));
        auto intensityVariance = config.get_float("flickerIntensityVariance", 0.0);
        if (!intensityVariance)
            return std::unexpected(std::move(intensityVariance.error()));
        auto flicker = PeriodicFunction<float>::create(random, *period, *minimum, *maximum,
                                                       *periodVariance, *intensityVariance);
        if (!flicker)
            return std::unexpected(ObjectException("Invalid object light flicker settings",
                                                   std::move(flicker.error())));
        object.lightFlickering = std::move(*flicker);
    }
    return {};
}

}  // namespace

std::expected<std::shared_ptr<ObjectConfig>, StarException>
ObjectDatabase::read_config_(String const& path,
                             std::optional<OrientationInputs> const& inputs) const {
    auto const& assets = assets_;
    auto result = [&,
                   &root = root_]() -> std::expected<std::shared_ptr<ObjectConfig>, StarException> {
        auto configResult = assets->json(path);
        if (!configResult)
            return std::unexpected(std::move(configResult.error()));
        auto config = std::move(*configResult);
        auto objectConfig = std::make_shared<ObjectConfig>();
        objectConfig->path = path;
        objectConfig->config = config;
        auto nameResult = config.get_string("objectName");
        if (!nameResult)
            return std::unexpected(std::move(nameResult.error()));
        auto name = std::move(*nameResult);
        objectConfig->name = std::move(name);
        auto typeResult = config.get_string("objectType", "object");
        if (!typeResult)
            return std::unexpected(std::move(typeResult.error()));
        auto type = std::move(*typeResult);
        objectConfig->type = std::move(type);
        auto raceResult = config.get_string("race", "generic");
        if (!raceResult)
            return std::unexpected(std::move(raceResult.error()));
        auto race = std::move(*raceResult);
        objectConfig->race = std::move(race);
        auto categoryResult = config.get_string("category", "other");
        if (!categoryResult)
            return std::unexpected(std::move(categoryResult.error()));
        auto category = std::move(*categoryResult);
        objectConfig->category = std::move(category);
        auto readStringList =
            [&config](String const& key) -> std::expected<StringList, StarException> {
            auto field = config.find(key);
            if (!field)
                return std::unexpected(std::move(field.error()));
            if (!*field)
                return StringList{};
            return json_to_string_list((**field).get());
        };
        auto colonyTags = readStringList("colonyTags");
        if (!colonyTags)
            return std::unexpected(std::move(colonyTags.error()));
        objectConfig->colonyTags = std::move(*colonyTags);
        auto scripts = readStringList("scripts");
        if (!scripts)
            return std::unexpected(std::move(scripts.error()));
        std::ranges::for_each(*scripts, [&](String& script) {
            script = AssetPath::relative_to(path, script);
        });
        objectConfig->scripts = std::move(*scripts);
        auto animationScripts = readStringList("animationScripts");
        if (!animationScripts)
            return std::unexpected(std::move(animationScripts.error()));
        std::ranges::for_each(*animationScripts, [&](String& script) {
            script = AssetPath::relative_to(path, script);
        });
        objectConfig->animationScripts = std::move(*animationScripts);
        auto priceResult = config.get_int("price", 0);
        if (!priceResult)
            return std::unexpected(std::move(priceResult.error()));
        auto price = std::move(*priceResult);
        objectConfig->price = std::move(price);
        if (objectConfig->price == 0)
            objectConfig->price = 1;
        auto hasObjectItemResult = config.get_bool("hasObjectItem", true);
        if (!hasObjectItemResult)
            return std::unexpected(std::move(hasObjectItemResult.error()));
        auto hasObjectItem = std::move(*hasObjectItemResult);
        objectConfig->hasObjectItem = std::move(hasObjectItem);
        auto scannableResult = config.get_bool("scannable", true);
        if (!scannableResult)
            return std::unexpected(std::move(scannableResult.error()));
        auto scannable = std::move(*scannableResult);
        objectConfig->scannable = std::move(scannable);
        if (objectConfig->hasObjectItem) {
            auto printableResult = config.get_bool("printable", objectConfig->scannable);
            if (!printableResult)
                return std::unexpected(std::move(printableResult.error()));
            auto printable = std::move(*printableResult);
            objectConfig->printable = std::move(printable);
        } else {
            objectConfig->printable = false;
        }
        auto retainObjectParametersInItemResult =
            config.get_bool("retainObjectParametersInItem", false);
        if (!retainObjectParametersInItemResult)
            return std::unexpected(std::move(retainObjectParametersInItemResult.error()));
        auto retainObjectParametersInItem = std::move(*retainObjectParametersInItemResult);
        objectConfig->retainObjectParametersInItem = std::move(retainObjectParametersInItem);
        if (auto containsResult = config.contains("breakDropPool"); !containsResult)
            return std::unexpected(std::move(containsResult.error()));
        else if (*containsResult) {
            auto breakDropPoolResult = config.get_string("breakDropPool");
            if (!breakDropPoolResult)
                return std::unexpected(std::move(breakDropPoolResult.error()));
            auto breakDropPool = std::move(*breakDropPoolResult);
            objectConfig->breakDropPool = std::move(breakDropPool);
        }
        auto breakOptions = config.find("breakDropOptions");
        if (!breakOptions)
            return std::unexpected(std::move(breakOptions.error()));
        if (*breakOptions) {
            auto optionGroups = (*breakOptions)->get().iterate_array();
            if (!optionGroups)
                return std::unexpected(std::move(optionGroups.error()));
            for (auto const& choices : *optionGroups) {
                auto choicesArray = choices.iterate_array();
                if (!choicesArray)
                    return std::unexpected(std::move(choicesArray.error()));
                List<ItemDescriptor> group;
                for (auto const& choice : *choicesArray) {
                    auto itemName = choice.get_string(0);
                    if (!itemName)
                        return std::unexpected(std::move(itemName.error()));
                    auto itemCount = choice.get_uint(1);
                    if (!itemCount)
                        return std::unexpected(std::move(itemCount.error()));
                    auto itemParameters = choice.get_object(2);
                    if (!itemParameters)
                        return std::unexpected(std::move(itemParameters.error()));
                    auto descriptor =
                        ItemDescriptor::create(*itemName, static_cast<std::size_t>(*itemCount),
                                               *itemParameters);
                    if (!descriptor)
                        return std::unexpected(std::move(descriptor.error()));
                    group.push_back(std::move(*descriptor));
                }
                objectConfig->breakDropOptions.push_back(std::move(group));
            }
            // Explicit empty break options mean always dropping nothing.
            if (objectConfig->breakDropOptions.empty())
                objectConfig->breakDropOptions.push_back({});
        }
        if (auto containsResult = config.contains("smashDropPool"); !containsResult)
            return std::unexpected(std::move(containsResult.error()));
        else if (*containsResult) {
            auto smashDropPoolResult = config.get_string("smashDropPool");
            if (!smashDropPoolResult)
                return std::unexpected(std::move(smashDropPoolResult.error()));
            auto smashDropPool = std::move(*smashDropPoolResult);
            objectConfig->smashDropPool = std::move(smashDropPool);
        }
        auto smashOptions = config.find("smashDropOptions");
        if (!smashOptions)
            return std::unexpected(std::move(smashOptions.error()));
        if (*smashOptions) {
            auto optionGroups = (*smashOptions)->get().iterate_array();
            if (!optionGroups)
                return std::unexpected(std::move(optionGroups.error()));
            for (auto const& choices : *optionGroups) {
                auto choicesArray = choices.iterate_array();
                if (!choicesArray)
                    return std::unexpected(std::move(choicesArray.error()));
                List<ItemDescriptor> group;
                for (auto const& choice : *choicesArray) {
                    auto descriptor = ItemDescriptor::create(choice);
                    if (!descriptor)
                        return std::unexpected(std::move(descriptor.error()));
                    group.push_back(std::move(*descriptor));
                }
                objectConfig->smashDropOptions.push_back(std::move(group));
            }
        }
        auto field12Result = config.get_array("smashSounds", JsonArray());
        if (!field12Result)
            return std::unexpected(std::move(field12Result.error()));
        auto field12 = std::move(*field12Result);
        for (auto const& sound : field12) {
            auto field13Result = sound.to_string();
            if (!field13Result)
                return std::unexpected(std::move(field13Result.error()));
            auto field13 = std::move(*field13Result);
            objectConfig->smashSoundOptions.push_back(AssetPath::relative_to(path, field13));
        }
        if (auto containsResult = config.contains("smashParticles"); !containsResult)
            return std::unexpected(std::move(containsResult.error()));
        else if (*containsResult) {
            auto smashParticlesResult = config.get_array("smashParticles");
            if (!smashParticlesResult)
                return std::unexpected(std::move(smashParticlesResult.error()));
            auto smashParticles = std::move(*smashParticlesResult);
            objectConfig->smashParticles = std::move(smashParticles);
        }
        auto smashableResult = config.get_bool("smashable", false);
        if (!smashableResult)
            return std::unexpected(std::move(smashableResult.error()));
        auto smashable = std::move(*smashableResult);
        objectConfig->smashable = std::move(smashable);
        auto smashOnBreakResult = config.get_bool("smashOnBreak", objectConfig->smashable);
        if (!smashOnBreakResult)
            return std::unexpected(std::move(smashOnBreakResult.error()));
        auto smashOnBreak = std::move(*smashOnBreakResult);
        objectConfig->smashOnBreak = std::move(smashOnBreak);
        auto unbreakableResult = config.get_bool("unbreakable", false);
        if (!unbreakableResult)
            return std::unexpected(std::move(unbreakableResult.error()));
        auto unbreakable = std::move(*unbreakableResult);
        objectConfig->unbreakable = std::move(unbreakable);
        if (objectConfig->unbreakable)
            objectConfig->smashable = false;
        auto damageTableSource =
            config.get("damageTable", "/objects/defaultParameters.config:damageTable");
        if (!damageTableSource)
            return std::unexpected(std::move(damageTableSource.error()));
        std::optional<String> damageTablePath;
        if (damageTableSource->is_type(Json::Type::String)) {
            auto sourcePath = damageTableSource->to_string();
            if (!sourcePath)
                return std::unexpected(std::move(sourcePath.error()));
            damageTablePath = std::move(*sourcePath);
        }
        auto damageTable = assets->fetch_json(*damageTableSource);
        if (!damageTable)
            return std::unexpected(
                assets->with_asset_context(std::move(damageTable.error()),
                                           damageTablePath ? *damageTablePath : path,
                                           "Loading object damage table"));
        auto damageHealth = config.opt_float("health");
        if (!damageHealth)
            return std::unexpected(std::move(damageHealth.error()));
        auto harvestLevel = config.opt_uint("harvestLevel");
        if (!harvestLevel)
            return std::unexpected(std::move(harvestLevel.error()));
        auto tileDamage =
            TileDamageParameters::create(*assets, *damageTable, *damageHealth, *harvestLevel);
        if (!tileDamage)
            return std::unexpected(
                assets->with_asset_context(std::move(tileDamage.error()),
                                           damageTablePath ? *damageTablePath : path,
                                           "Loading object damage table"));
        objectConfig->tileDamageParameters = std::move(*tileDamage);
        auto damageShakeMagnitudeResult = config.get_float("damageShakeMagnitude", 0.2f);
        if (!damageShakeMagnitudeResult)
            return std::unexpected(std::move(damageShakeMagnitudeResult.error()));
        auto damageShakeMagnitude = std::move(*damageShakeMagnitudeResult);
        objectConfig->damageShakeMagnitude = std::move(damageShakeMagnitude);
        auto damageMaterialKindResult = config.get_string("damageMaterialKind", "solid");
        if (!damageMaterialKindResult)
            return std::unexpected(std::move(damageMaterialKindResult.error()));
        auto damageMaterialKind = std::move(*damageMaterialKindResult);
        objectConfig->damageMaterialKind = std::move(damageMaterialKind);
        if (auto damageTeam = read_object_damage_team(config, objectConfig->damageTeam);
            !damageTeam)
            return std::unexpected(std::move(damageTeam.error()));
        if (auto lighting = read_object_lighting(root.presentation_random(), config, *objectConfig);
            !lighting)
            return std::unexpected(std::move(lighting.error()));
        auto soundEffectResult = config.get_string("soundEffect", "");
        if (!soundEffectResult)
            return std::unexpected(std::move(soundEffectResult.error()));
        auto soundEffect = std::move(*soundEffectResult);
        objectConfig->soundEffect = std::move(soundEffect);
        auto soundEffectRangeMultiplierResult =
            config.get_float("soundEffectRangeMultiplier", 1.0f);
        if (!soundEffectRangeMultiplierResult)
            return std::unexpected(std::move(soundEffectRangeMultiplierResult.error()));
        auto soundEffectRangeMultiplier = std::move(*soundEffectRangeMultiplierResult);
        objectConfig->soundEffectRangeMultiplier = std::move(soundEffectRangeMultiplier);
        auto field34Result = config.get_array("statusEffects", JsonArray());
        if (!field34Result)
            return std::unexpected(std::move(field34Result.error()));
        auto field34 = std::move(*field34Result);
        for (auto const& effect : field34) {
            auto field35Result = json_to_persistent_status_effect(effect);
            if (!field35Result)
                return std::unexpected(std::move(field35Result.error()));
            auto field35 = std::move(*field35Result);
            objectConfig->statusEffects.push_back(std::move(field35));
        }
        auto touchDamageConfigResult = parse_touch_damage(*assets, path, config);
        if (!touchDamageConfigResult)
            return std::unexpected(std::move(touchDamageConfigResult.error()));
        auto touchDamageConfig = std::move(*touchDamageConfigResult);
        objectConfig->touchDamageConfig = std::move(touchDamageConfig);
        auto minimumLiquidLevelResult = config.opt_float("minimumLiquidLevel");
        if (!minimumLiquidLevelResult)
            return std::unexpected(std::move(minimumLiquidLevelResult.error()));
        auto minimumLiquidLevel = std::move(*minimumLiquidLevelResult);
        objectConfig->minimumLiquidLevel = std::move(minimumLiquidLevel);
        auto maximumLiquidLevelResult = config.opt_float("maximumLiquidLevel");
        if (!maximumLiquidLevelResult)
            return std::unexpected(std::move(maximumLiquidLevelResult.error()));
        auto maximumLiquidLevel = std::move(*maximumLiquidLevelResult);
        objectConfig->maximumLiquidLevel = std::move(maximumLiquidLevel);
        auto liquidCheckIntervalResult = config.get_float("liquidCheckInterval", 0.5);
        if (!liquidCheckIntervalResult)
            return std::unexpected(std::move(liquidCheckIntervalResult.error()));
        auto liquidCheckInterval = std::move(*liquidCheckIntervalResult);
        objectConfig->liquidCheckInterval = std::move(liquidCheckInterval);
        auto healthResult = config.get_float("health", 1);
        if (!healthResult)
            return std::unexpected(std::move(healthResult.error()));
        auto health = std::move(*healthResult);
        objectConfig->health = std::move(health);
        auto readAnimation = [&](Json const& value) -> std::expected<Json, StarException> {
            if (!value.is_type(Json::Type::String))
                return value;
            auto reference = value.to_string();
            if (!reference)
                return std::unexpected(std::move(reference.error()));
            auto animationPath = AssetPath::relative_to(path, *reference);
            auto animation = assets->json(animationPath);
            if (!animation)
                return std::unexpected(assets->with_asset_context(std::move(animation.error()),
                                                                  animationPath,
                                                                  "Loading object animation"));
            return animation;
        };
        auto field36Result = config.get("animation", Json());
        if (!field36Result)
            return std::unexpected(std::move(field36Result.error()));
        auto field36 = std::move(*field36Result);
        if (field36) {
            auto animationConfigResult = readAnimation(field36);
            if (!animationConfigResult)
                return std::unexpected(std::move(animationConfigResult.error()));
            auto animationConfig = std::move(*animationConfigResult);
            objectConfig->animationConfig = std::move(animationConfig);
            auto field37Result = config.get("animationCustom", Json());
            if (!field37Result)
                return std::unexpected(std::move(field37Result.error()));
            auto field37 = std::move(*field37Result);
            if (field37) {
                auto field38Result = readAnimation(field37);
                if (!field38Result)
                    return std::unexpected(std::move(field38Result.error()));
                auto field38 = std::move(*field38Result);
                auto field39 = json_merge(objectConfig->animationConfig, field38);
                objectConfig->animationConfig = std::move(field39);
            }
        }
        auto field40Result = config.get("orientations");
        if (!field40Result)
            return std::unexpected(std::move(field40Result.error()));
        auto field40 = std::move(*field40Result);
        auto orientationsResult =
            inputs ? parse_orientations_impl_(root, *inputs, path, field40, config, true)
                   : parse_orientations(root, path, field40, config, true);
        if (!orientationsResult)
            return std::unexpected(std::move(orientationsResult.error()));
        auto orientations = std::move(*orientationsResult);
        objectConfig->orientations = std::move(orientations);
        // Keep compatibility with base-level particle emitter specifications.
        List<ObjectOrientation::ParticleEmissionEntry> particleEmitters;
        if (auto emitters = read_particle_emitters(root, path, config, particleEmitters); !emitters)
            return std::unexpected(std::move(emitters.error()));
        for (auto const& orientation : objectConfig->orientations)
            orientation->particleEmitters.append_range(particleEmitters);
        auto rootingResult = config.get_bool("rooting", false);
        if (!rootingResult)
            return std::unexpected(std::move(rootingResult.error()));
        auto rooting = std::move(*rootingResult);
        objectConfig->rooting = std::move(rooting);
        auto biomePlacedResult = config.get_bool("biomePlaced", false);
        if (!biomePlacedResult)
            return std::unexpected(std::move(biomePlacedResult.error()));
        auto biomePlaced = std::move(*biomePlacedResult);
        objectConfig->biomePlaced = std::move(biomePlaced);
        return objectConfig;
    }();
    if (!result)
        return std::unexpected(
            ObjectException(Star::format("Error loading object '{}'", path),
                            assets->with_asset_context(std::move(result.error()), path,
                                                       "Loading object configuration")));
    return result;
}

std::expected<ObjectPlacementPreview, StarException>
ObjectDatabase::cursor_hint_drawables(World const& world, String const& objectName,
                                      Vec2I const& position, Direction direction,
                                      Json const& parameters, bool testPlacement) const {
    auto configResult = get_config(objectName);
    if (!configResult)
        return std::unexpected(std::move(configResult.error()));
    auto const& config = **configResult;
    auto metadata = root_.content().get<ImageMetadataDatabase>();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    auto placementImage = json_merge_query("placementImage", config.config, parameters);
    if (!placementImage)
        return std::unexpected(std::move(placementImage.error()));

    ObjectPlacementPreview preview;
    std::optional<List<std::shared_ptr<ObjectOrientation>>> custom;
    std::size_t index = npos;
    if (testPlacement || placementImage->is_null()) {
        auto parsed = parse_custom_orientations_(root_, config, parameters, false);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        custom = std::move(*parsed);
        auto selected =
            ObjectConfig::find_valid_orientation(custom ? *custom : config.orientations, world,
                                                 world.geometry().xwrap(position), direction);
        if (!selected)
            return std::unexpected(std::move(selected.error()));
        index = *selected;
        preview.placeable = index != npos;
    }
    if (!placementImage->is_null()) {
        auto image = placementImage->to_string();
        if (!image)
            return std::unexpected(std::move(image.error()));
        if (direction == Direction::Left)
            *image += "?flipx";
        auto offset = json_merge_query_def("placementImagePosition", JsonArray{0, 0}, config.config,
                                           parameters)
                          .and_then(json_to_vec2f);
        if (!offset)
            return std::unexpected(std::move(offset.error()));
        auto drawable =
            Drawable::make_image(**metadata, AssetPath::relative_to(config.path, *image),
                                 1.0f / TILE_PIXELS, false,
                                 Vec2F(position) + *offset / TILE_PIXELS);
        if (!drawable)
            return std::unexpected(std::move(drawable.error()));
        preview.drawables.push_back(std::move(*drawable));
        return preview;
    }

    auto const& orientations = custom ? *custom : config.orientations;
    if (index == npos) {
        // Database previews prefer the last affinity match; object previews
        // historically choose the first. Do not unify those fallback orders.
        index = 0;
        for (std::size_t i = 0; i < orientations.size(); ++i)
            if (orientations[i]->directionAffinity == direction)
                index = i;
    }
    auto entry = orientations.at(index);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    auto const& orientation = *entry->get();
    auto imageKeys = orientation_image_keys(orientation.config, config.config, parameters);
    if (!imageKeys)
        return std::unexpected(std::move(imageKeys.error()));
    preview.drawables.reserve(orientation.imageLayers.size());
    for (auto const& layer : orientation.imageLayers) {
        Drawable drawable = layer;
        if (drawable.is_image()) {
            auto& image = drawable.image_part().image;
            image = AssetPath::join(image).replace_tags(*imageKeys, true, "default");
        }
        if (orientation.flipImages) {
            auto bounds = drawable.bound_box(**metadata, false);
            if (!bounds)
                return std::unexpected(std::move(bounds.error()));
            drawable.scale(Vec2F(-1, 1), bounds->center() - drawable.position);
        }
        preview.drawables.push_back(std::move(drawable));
    }
    Drawable::translate_all(preview.drawables, Vec2F(position) + orientation.imagePosition);
    return preview;
}

}  // namespace Star
