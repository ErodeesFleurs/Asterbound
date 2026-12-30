import star.animation_timing;
import star.output_proxy;
import star.memory;
import star.json_extra;
import star.json;
import star.json_diagnostic;
import star.json_fields;
import star.json_schema;
import star.poly;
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
    auto rate = config.get<float>("emissionRate", 0.0f);
    if (!rate)
        return std::unexpected(std::move(rate.error()).with_context("Reading object emissionRate"));
    if (!is_finite(*rate))
        return std::unexpected(
            ObjectException::format("Object '{}' particle emissionRate must be finite", path));
    auto variance = config.get<float>("emissionVariance", 0.0f);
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
    auto readParticle = [&](String const& key) -> std::expected<Particle, StarException> {
        auto value = config.opt(key);
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (!*value)
            return Particle::create(root, JsonObject{}, path);
        if (auto object = (**value).object_ref(); !object)
            return std::unexpected(
                json_diagnostic::child<JsonObject>(std::move(object.error()), config, key));
        return Particle::create(root, **value, path);
    };
    auto particle = readParticle("particle");
    if (!particle)
        return std::unexpected(std::move(particle.error()));
    result.particle = std::move(*particle);
    auto varianceParticle = readParticle("particleVariance");
    if (!varianceParticle)
        return std::unexpected(std::move(varianceParticle.error()));
    result.particleVariance = std::move(*varianceParticle);

    using namespace json_fields;
    auto origin = Vec2F::filled(TILE_PIXELS * 0.5f);
    if (auto read = read_fields(config, if_present("pixelOrigin", origin),
                                defaulted("placeInSpaces", result.placeInSpaces, false));
        !read)
        return std::unexpected(std::move(read.error()));
    result.particle.position += origin / TILE_PIXELS;
    return result;
}

std::expected<bool, StarException> ObjectOrientation::placement_valid(World const& world,
                                                                      Vec2I const& position) const {
    for (Vec2I space : spaces) {
        space += position;
        auto occupiedResult = world.tile_is_occupied(space, TileLayer::Foreground, false, true);
        if (!occupiedResult)
            return occupiedResult;
        if (*occupiedResult)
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
                return connectableResult;
            auto connectable = *connectableResult;
            if (!connectable)
                return false;
            if (anchor.tilled) {
                auto tilledResult = materialDatabase->is_tilled_mod(world.mod(space, anchor.layer));
                if (!tilledResult)
                    return tilledResult;
                auto tilled = *tilledResult;
                if (!tilled)
                    return false;
            }
            if (anchor.soil) {
                auto soilResult = materialDatabase->is_soil(world.material(space, anchor.layer));
                if (!soilResult)
                    return soilResult;
                auto soil = *soilResult;
                if (!soil)
                    return false;
            }
            if (anchor.material && world.material(space, anchor.layer) != *anchor.material)
                return false;
            return true;
        }();
        if (!valid)
            return valid;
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
    auto touchDamage = config.get("touchDamage", Json());
    if (!touchDamage || !touchDamage->is_type(Json::Type::String))
        return touchDamage;
    auto damagePath = AssetPath::relative_to(path, touchDamage->string_ref()->get());
    auto damage = assets.json(damagePath);
    if (!damage)
        return std::unexpected(assets.with_asset_context(std::move(damage.error()), damagePath,
                                                         "Loading object touch damage"));
    return damage;
}

namespace {

std::expected<StringMap<String>, StarException>
orientation_image_keys(Json const& orientation, Json const& base,
                       std::same_as<Json> auto const&... overrides) {
    String color = "default";
    if (auto read = json_fields::read_fields(orientation, json_fields::if_present("color", color));
        !read)
        return std::unexpected(std::move(read.error()));
    StringMap<String> keys;
    keys.set("color", std::move(color));
    auto merged = json_merge_query_def("imageKeys", JsonObject(), base, orientation, overrides...);
    if (!merged)
        return std::unexpected(std::move(merged.error()));
    auto entries = merged->iterate_object();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    for (auto const& [key, entry] : *entries) {
        auto value = entry.template as<String>();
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
        auto entries = (*multiple)->array_ref();
        if (!entries)
            return std::unexpected(std::move(entries.error()));
        emitters.reserve(emitters.size() + entries->get().size());
        for (auto const& entry : entries->get()) {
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
    return parse_orientations_impl_(root, std::nullopt, path, configList, baseConfig, loadEmitters,
                                    {});
}

std::expected<List<std::shared_ptr<ObjectOrientation>>, StarException>
ObjectDatabase::parse_orientations_impl_(Root& root,
                                         std::optional<OrientationInputs> const& resources,
                                         String const& path, Json const& configList,
                                         Json const& baseConfig, bool loadEmitters,
                                         std::span<Json const> overrides) {
    if (!resources) {
        auto view = root.content().snapshot<MaterialDatabase, ImageMetadataDatabase>();
        if (!view)
            return std::unexpected(std::move(view.error()));
        auto binding = view->bind();
        OrientationInputs inputs{view->assets(), view->get<MaterialDatabase>().get(),
                                 view->get<ImageMetadataDatabase>().get()};
        return parse_orientations_impl_(root, inputs, path, configList, baseConfig, loadEmitters,
                                        overrides);
    }
    auto const& inputs = *resources;
    using namespace json_fields;
    List<std::shared_ptr<ObjectOrientation>> res;
    auto sourceConfigs = configList.array_ptr();
    if (!sourceConfigs)
        return std::unexpected(std::move(sourceConfigs.error()));
    auto const& configs = **sourceConfigs;
    // Reject malformed entries before parsing any orientation-specific fields.
    std::size_t legacyCount = 0;
    for (auto const& entry : configs) {
        auto object = entry.object_ref();
        if (!object)
            return std::unexpected(std::move(object.error()));
        legacyCount += object->get().contains("dualImage") || object->get().contains("leftImage");
    }
    JsonArray expanded;
    if (legacyCount) {
        expanded.reserve(configs.size() + legacyCount);
        for (auto const& entry : configs) {
            auto const& object = entry.object_ref()->get();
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
    bool rightHalf = false;
    for (auto const& orientationSettings : orderedConfigs) {
        auto orientation = std::make_shared<ObjectOrientation>();
        orientation->config = orientationSettings;
        auto layers = orientationSettings.find("imageLayers");
        if (!layers)
            return std::unexpected(std::move(layers.error()));

        // Geometry-only overrides keep the declared media. Legacy pairs consume
        // one input override but can replace their left and right images separately.
        std::optional<AssetReferenceScope> customMedia;
        bool customEmitters = false;
        if (!overrides.empty()) {
            auto const& fields = orientationSettings.object_ref()->get();
            bool dual = fields.contains("dualImage");
            bool paired = dual || fields.contains("leftImage");
            auto const& patch = overrides.front().object_ref()->get();
            auto replacesImage = [&] {
                if (*layers)
                    return patch.contains("imageLayers");
                if (dual)
                    return patch.contains("dualImage");
                if (paired)
                    return rightHalf ? patch.contains("rightImage") : patch.contains("leftImage");
                return patch.contains("image");
            };
            if (replacesImage())
                customMedia.emplace(nullptr);
            auto placement = patch.find("placementImage");
            orientation->customPlacementImage =
                placement != patch.end() && !placement->second.is_null();
            customEmitters =
                patch.contains("particleEmitter") || patch.contains("particleEmitters");
            rightHalf = paired && !rightHalf;
            if (!rightHalf)
                overrides = overrides.subspan(1);
        }
        if (*layers) {
            auto readLayer = [&](Json const& layer) -> std::expected<Drawable, StarException> {
                struct LayerOverrides {
                    std::optional<String> image;
                    std::optional<bool> centered;
                } settings;
                constexpr auto LAYER_FIELDS =
                    json_read_schema(read_optional("image", &LayerOverrides::image),
                                     read_optional("centered", &LayerOverrides::centered));
                if (auto read = LAYER_FIELDS.read_into(layer, settings); !read)
                    return std::unexpected(std::move(read.error()));
                auto const& [image, centered] = settings;
                Json drawableConfig = layer;
                if (image || !centered) {
                    // Resolve both overrides in one writable copy of the layer.
                    auto fields = layer.as<JsonObject>();
                    if (!fields)
                        return std::unexpected(std::move(fields.error()));
                    if (image)
                        (*fields)["image"] = AssetPath::relative_to(path, *image);
                    if (!centered)
                        (*fields)["centered"] = false;
                    drawableConfig = Json(std::move(*fields));
                }
                auto drawable = Drawable::create(inputs.images, drawableConfig);
                if (drawable)
                    drawable->scale(1.0f / TILE_PIXELS);
                return drawable;
            };
            auto parsed = json_to_list<Drawable>((*layers)->get(), readLayer);
            if (!parsed)
                return std::unexpected(
                    json_diagnostic::at(std::move(parsed.error()), "imageLayers"));
            orientation->imageLayers = std::move(*parsed);
        } else {
            auto image = orientationSettings.get<String>("image");
            if (!image)
                return std::unexpected(std::move(image.error()));
            auto drawable =
                Drawable::make_image(inputs.images, AssetPath::relative_to(path, *image),
                                     1.0 / TILE_PIXELS, false, {});
            if (!drawable)
                return std::unexpected(std::move(drawable.error()));
            auto fullbright = orientationSettings.get<bool>("fullbright", false);
            if (!fullbright)
                return std::unexpected(std::move(fullbright.error()));
            drawable->fullbright = *fullbright;
            orientation->imageLayers.push_back(std::move(*drawable));
        }
        constexpr auto RENDER_LAYER = [](Json const& value) {
            return value.as<String>().and_then(
                [](String const& name) { return parse_render_layer(name); });
        };
        constexpr auto IMAGE_FIELDS =
            json_read_schema(read_defaulted("renderLayer", &ObjectOrientation::renderLayer,
                                            RENDER_LAYER_OBJECT, RENDER_LAYER),
                             read_defaulted("flipImages", &ObjectOrientation::flipImages, false),
                             read_defaulted("imagePosition", &ObjectOrientation::imagePosition,
                                            {}));
        if (auto read = IMAGE_FIELDS.read_into(orientationSettings, *orientation); !read)
            return std::unexpected(std::move(read.error()));
        auto const imagePosition = orientation->imagePosition;
        orientation->imagePosition = imagePosition / TILE_PIXELS;
        auto frames = orientationSettings.get<double>("frames", 1.0);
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
        auto cycle = orientationSettings.get<double>("animationCycle", 1.0);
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
        auto spaces = orientationSettings.find("spaces");
        if (!spaces)
            return std::unexpected(std::move(spaces.error()));
        if (*spaces) {
            auto parsed = (*spaces)->get().as<List<Vec2I>>();
            if (!parsed)
                return std::unexpected(json_diagnostic::at(std::move(parsed.error()), "spaces"));
            orientation->spaces = std::move(*parsed);
        } else {
            orientation->spaces = {{0, 0}};
        }
        auto spaceScan = orientationSettings.find("spaceScan");
        if (!spaceScan)
            return std::unexpected(std::move(spaceScan.error()));
        if (*spaceScan) {
            auto spaceScanSpaces = Set<Vec2I>::from(orientation->spaces);
            auto imageKeys = orientation_image_keys(orientationSettings, baseConfig);
            if (!imageKeys)
                return std::unexpected(std::move(imageKeys.error()));
            // Non-image layers never consume or validate the scan threshold.
            std::optional<float> threshold;
            for (auto const& layer : orientation->imageLayers) {
                if (layer.is_image()) {
                    auto image = AssetPath::join(layer.image_part().image)
                                     .replace_tags(*imageKeys, true, "default");
                    if (!threshold) {
                        auto value = (*spaceScan)->get().as<double>();
                        if (!value)
                            return std::unexpected(
                                json_diagnostic::at(std::move(value.error()), "spaceScan"));
                        if (!is_finite(*value) ||
                            std::abs(*value) > std::numeric_limits<float>::max())
                            return std::unexpected(
                                ObjectException("spaceScan exceeds the finite float range"));
                        threshold = static_cast<float>(*value);
                    }
                    auto scannedResult =
                        inputs.images
                            .image_spaces(image,
                                          imagePosition +
                                              (layer.position +
                                               layer.image_part().transformation.transform_point(
                                                   Vec2F())) *
                                                  TILE_PIXELS,
                                          *threshold, orientation->flipImages);
                    if (!scannedResult)
                        return std::unexpected(std::move(scannedResult.error()));
                    spaceScanSpaces.insert_range(*scannedResult);
                }
            }
            orientation->spaces = spaceScanSpaces.values();
        }
        customMedia.reset();
        orientation->boundBox = RectI::bound_box_of_points(orientation->spaces);
        struct AnchorSettings {
            bool tilled;
            bool soil;
            std::optional<MaterialId> material;
            std::optional<Json> anchors;
        } anchorSettings;
        constexpr auto ANCHOR_FIELDS =
            json_read_schema(read_defaulted("requireTilledAnchors", &AnchorSettings::tilled, false),
                             read_defaulted("requireSoilAnchors", &AnchorSettings::soil, false),
                             read_optional("anchorMaterial", &AnchorSettings::material,
                                           [](Json const& value,
                                              MaterialDatabase const& materials) {
                                               return value.as<String>().and_then(
                                                   [&](String const& name) {
                                                       return materials.material_id(name);
                                                   });
                                           }),
                             read_optional("anchors", &AnchorSettings::anchors));
        if (auto read = read_fields(orientationSettings,
                                    optional("metaBoundBox", orientation->metaBoundBox));
            !read)
            return std::unexpected(std::move(read.error()));
        if (auto read =
                ANCHOR_FIELDS.read_into(orientationSettings, anchorSettings, inputs.materials);
            !read)
            return std::unexpected(std::move(read.error()));
        auto const& [tilled, soil, anchorMaterial, anchors] = anchorSettings;
        if (anchors) {
            auto types = anchors->array_ref();
            if (!types)
                return std::unexpected(json_diagnostic::child<JsonArray>(std::move(types.error()),
                                                                         orientationSettings,
                                                                         String("anchors")));
            for (auto const& type : types->get()) {
                auto name = type.string_ref();
                if (!name)
                    return std::unexpected(std::move(name.error()));
                auto const& anchorType = name->get();
                if (anchorType == "background") {
                    for (auto space : orientation->spaces)
                        orientation->anchors.push_back(
                            {TileLayer::Background, space, tilled, soil, anchorMaterial});
                    continue;
                }
                Vec2I offset;
                if (anchorType == "left")
                    offset = {-1, 0};
                else if (anchorType == "bottom")
                    offset = {0, -1};
                else if (anchorType == "right")
                    offset = {1, 0};
                else if (anchorType == "top")
                    offset = {0, 1};
                else
                    return std::unexpected(
                        ObjectException::format("Unknown anchor type: {}", anchorType));
                auto const& bounds = orientation->boundBox;
                auto axis = offset[0] ? 0 : 1;
                auto edge = axis == 0 ? (offset[0] < 0 ? bounds.x_min() : bounds.x_max())
                                      : (offset[1] < 0 ? bounds.y_min() : bounds.y_max());
                for (auto space : orientation->spaces) {
                    if (space[axis] == edge)
                        orientation->anchors.push_back(
                            {TileLayer::Foreground, space + offset, tilled, soil, anchorMaterial});
                }
            }
        }
        auto addAnchors = [&](String const& key,
                              TileLayer layer) -> std::expected<void, StarException> {
            auto positions = orientationSettings.opt(key);
            if (!positions)
                return std::unexpected(std::move(positions.error()));
            if (!*positions)
                return {};
            auto entries = (**positions).array_ref();
            if (!entries)
                return std::unexpected(json_diagnostic::child<JsonArray>(std::move(entries.error()),
                                                                         orientationSettings, key));
            for (auto const& entry : entries->get()) {
                auto position = entry.as<Vec2I>();
                if (!position)
                    return std::unexpected(std::move(position.error()));
                orientation->anchors.push_back({layer, *position, tilled, soil, anchorMaterial});
            }
            return {};
        };
        if (auto read = addAnchors("bgAnchors", TileLayer::Background); !read)
            return std::unexpected(std::move(read.error()));
        if (auto read = addAnchors("fgAnchors", TileLayer::Foreground); !read)
            return std::unexpected(std::move(read.error()));

        constexpr auto DIRECTION =
            [](Json const& value) -> std::expected<Direction, StarException> {
            // An absent key has no affinity, but a present null means left.
            if (value.is_null())
                return Direction::Left;
            auto name = value.as<String>();
            if (!name)
                return std::unexpected(std::move(name.error()));
            return enum_value<DIRECTION_NAMES>(*name);
        };
        constexpr auto AFFINITY =
            json_read_schema(read_defaulted("anchorAny", &ObjectOrientation::anchorAny, false),
                             read_if_present("direction", &ObjectOrientation::directionAffinity,
                                             DIRECTION));
        if (auto read = AFFINITY.read_into(orientationSettings, *orientation); !read)
            return std::unexpected(std::move(read.error()));
        String collisionType;
        if (auto read =
                read_fields(orientationSettings, defaulted("collision", collisionType, "none"));
            !read)
            return std::unexpected(std::move(read.error()));
        auto materialSpaces = orientationSettings.find("materialSpaces");
        if (!materialSpaces)
            return std::unexpected(std::move(materialSpaces.error()));
        if (*materialSpaces) {
            auto readSpace = [&](Json const& space) -> std::expected<MaterialSpace, StarException> {
                auto name = space.get<String>(1);
                if (!name)
                    return std::unexpected(std::move(name.error()));
                auto position = space.get<Vec2I>(0);
                if (!position)
                    return std::unexpected(std::move(position.error()));
                auto material = inputs.materials.material_id(*name);
                if (!material)
                    return std::unexpected(std::move(material.error()));
                return MaterialSpace{*position, *material};
            };
            auto parsed = json_to_list<MaterialSpace>((*materialSpaces)->get(), readSpace);
            if (!parsed)
                return std::unexpected(
                    json_diagnostic::at(std::move(parsed.error()), "materialSpaces"));
            orientation->materialSpaces = std::move(*parsed);
        } else if (collisionType == "solid" || collisionType == "platform") {
            auto material =
                collisionType == "solid" ? OBJECT_SOLID_MATERIAL_ID : OBJECT_PLATFORM_MATERIAL_ID;
            auto collisionSpaces = orientationSettings.find("collisionSpaces");
            if (!collisionSpaces)
                return std::unexpected(std::move(collisionSpaces.error()));
            if (*collisionSpaces) {
                auto parsed =
                    json_to_list<MaterialSpace>((*collisionSpaces)->get(), [material](
                                                                               Json const& space) {
                        return space.as<Vec2I>().transform([material](Vec2I position) {
                            return MaterialSpace{position, material};
                        });
                    });
                if (!parsed)
                    return std::unexpected(
                        json_diagnostic::at(std::move(parsed.error()), "collisionSpaces"));
                orientation->materialSpaces = std::move(*parsed);
            } else {
                for (auto const& space : orientation->spaces) {
                    if (collisionType == "solid" || space[1] == orientation->boundBox.y_max())
                        orientation->materialSpaces.push_back({space, material});
                }
            }
        }
        constexpr auto SPACE_FIELDS =
            json_read_schema(read_if_present("interactiveSpaces",
                                             &ObjectOrientation::interactiveSpaces,
                                             json_decode<List<Vec2I>>),
                             read_defaulted("lightPosition", &ObjectOrientation::lightPosition, {}),
                             read_defaulted("beamAngle", &ObjectOrientation::beamAngle, 0.0f));
        if (auto read = SPACE_FIELDS.read_into(orientationSettings, *orientation); !read)
            return std::unexpected(std::move(read.error()));
        orientation->beamAngle *= constants::DEGREES_TO_RADIANS;
        // Placement only needs the effective geometry. In particular, parsing an
        // animated emitter there would consume the gameplay random stream.
        if (loadEmitters) {
            if (customEmitters)
                customMedia.emplace(nullptr);
            auto emitters = read_particle_emitters(root, path, orientationSettings,
                                                   orientation->particleEmitters);
            if (!emitters)
                return std::unexpected(
                    std::move(emitters.error())
                        .with_context(Star::format("Reading object '{}' orientation {} emitters",
                                                   path, res.size())));
        }
        auto area = orientationSettings.opt<PolyF>("statusEffectArea");
        if (!area)
            return std::unexpected(std::move(area.error()));
        orientation->statusEffectArea = std::move(*area);
        auto touchDamage = parse_touch_damage(inputs.assets, path, orientationSettings);
        if (!touchDamage)
            return std::unexpected(std::move(touchDamage.error()));
        orientation->touchDamageConfig = std::move(*touchDamage);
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
    if (auto queued = assets.queue_jsons(files->get()); !queued)
        return std::unexpected(std::move(queued.error()));
    for (auto const& entry : files->get()) {
        auto const& file = entry.string();
        auto name = [&]() -> std::expected<String, StarException> {
            auto config = assets.json(file);
            if (!config)
                return std::unexpected(std::move(config.error()));
            return config->get<String>("objectName");
        }();
        if (!name) {
            if (auto logged =
                    root.logger()
                        .error_exception(Star::format("Error loading object file {}", file),
                                         ExceptionDiagnostic(
                                             assets.with_asset_context(std::move(name.error()),
                                                                       file, "Loading object")));
                !logged)
                return std::unexpected(std::move(logged.error()));
        } else if (!database->paths_.try_emplace(*name, file).second) {
            auto error =
                assets.with_asset_context(ObjectException::
                                              format("Object {} defined twice, second time from {}",
                                                     *name, file),
                                          file, "Loading object");
            if (auto logged = root.logger().error_exception("Error loading object",
                                                            ExceptionDiagnostic(error));
                !logged)
                return std::unexpected(std::move(logged.error()));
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
            return parsed;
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
    struct Header {
        String name;
        Json parameters;
    };
    constexpr auto HEADER =
        json_read_schema(json_fields::read_required("name", &Header::name),
                         json_fields::read_required("parameters", &Header::parameters));
    Header original;
    if (auto read = HEADER.read_into(diskStore, original); !read)
        return std::unexpected(std::move(read.error()));
    Json newStore = diskStore;
    std::shared_ptr<Object> object;
    auto restore = [&](Json const& store, String const& name,
                       Json const& parameters) -> std::expected<void, StarException> {
        auto candidate = create_object(name, parameters);
        if (!candidate)
            return std::unexpected(std::move(candidate.error()));
        if (auto loaded = (*candidate)->read_stored_data(store); !loaded)
            return loaded;
        if (auto state = (*candidate)->set_net_states(); !state)
            return state;
        object = std::move(*candidate);
        return {};
    };
    auto attempt = [&](Json const& store) -> std::expected<void, StarException> {
        Header candidate;
        if (auto read = HEADER.read_into(store, candidate); !read)
            return read;
        return restore(store, candidate.name, candidate.parameters);
    };
    auto loaded = [&]() -> std::expected<void, StarException> {
        if (original.name == "perfectlygenericitem") {
            auto stored = original.parameters.find("genericItemStorage");
            if (!stored)
                // Keep the non-object diagnostic seen by recovery handlers.
                return std::unexpected(JsonException("contains() called on improper json type"));
            if (*stored) {
                newStore = (*stored)->get();
                return attempt(newStore);
            }
        }
        return restore(newStore, original.name, original.parameters);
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
    if (original.name == "perfectlygenericitem") {
        if (auto logged =
                root_.logger().error_exception(Star::format("Could not re-instantiate object '{}'",
                                                            original.name),
                                               ExceptionDiagnostic(originalError));
            !logged)
            return std::unexpected(std::move(logged.error()));
        return create_object(original.name, original.parameters);
    }
    if (auto logged =
            root_.logger().error_exception(Star::format("Could not instantiate object '{}'",
                                                        original.name),
                                           ExceptionDiagnostic(originalError));
        !logged)
        return std::unexpected(std::move(logged.error()));
    return create_object("perfectlygenericitem",
                         JsonObject{{"genericItemStorage", diskStore},
                                    {"shortdescription", original.name},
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
    auto base = config.config.get<JsonArray>("orientations");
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
    AssetReferenceScope reference(config.origin);
    auto parsed = parse_orientations_impl_(root, std::nullopt, config.path, Json(std::move(*base)),
                                           config.config, loadEmitters, entries);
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

std::expected<std::shared_ptr<Object>, StarException> ObjectDatabase::create_for_placement(
    World const& world, String const& objectName, Vec2I const& position, Direction direction,
    Json const& parameters,
    std::function<std::expected<bool, StarException>(RectI const&)> const& prepareTerrain) const {
    return create_for_placement_(world, objectName, position, direction, parameters, prepareTerrain,
                                 Placement::Deferred);
}

std::expected<std::shared_ptr<Object>, StarException> ObjectDatabase::create_for_placement_(
    World const& world, String const& objectName, Vec2I const& position, Direction direction,
    Json const& parameters,
    std::function<std::expected<bool, StarException>(RectI const&)> const& prepareTerrain,
    Placement placement) const {
    auto config = get_config(objectName);
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto wrapped = world.geometry().xwrap(position);
    auto findOrientation = [&](std::span<std::shared_ptr<ObjectOrientation> const> orientations)
        -> std::expected<std::size_t, StarException> {
        if (prepareTerrain) {
            // Instance orientations can extend beyond the map brush, including
            // their support tiles. Inspect the same parsed variants used below.
            RectI offsets(Vec2I{}, Vec2I{});
            for (auto const& orientation : orientations) {
                if (!orientation->spaces.empty())
                    offsets.combine(orientation->boundBox);
                for (auto const& material : orientation->materialSpaces)
                    offsets.combine(material.space);
                for (auto const& anchor : orientation->anchors)
                    offsets.combine(anchor.position);
            }
            for (unsigned axis = 0; axis != 2; ++axis)
                if (!std::in_range<int>(std::int64_t{wrapped[axis]} + offsets.min()[axis]) ||
                    !std::in_range<int>(std::int64_t{wrapped[axis]} + offsets.max()[axis] + 1))
                    return npos;
            auto ready =
                prepareTerrain({wrapped + offsets.min(), wrapped + offsets.max() + Vec2I{1, 1}});
            if (!ready)
                return std::unexpected(std::move(ready.error()));
            if (!*ready)
                return npos;
        }
        return ObjectConfig::find_valid_orientation(orientations, world, wrapped, direction);
    };
    auto custom = custom_orientation_overrides(parameters);
    std::shared_ptr<Object> object;
    if (custom) {
        // Parse instance orientations once, including animated particle definitions.
        auto created = construct_object_(*config, parameters);
        if (!created)
            return created;
        object = std::move(*created);
    }
    auto index = findOrientation(object ? object->get_orientations_() : (*config)->orientations);
    if (!index)
        return std::unexpected(std::move(index.error()));
    if (*index == npos)
        return std::shared_ptr<Object>{};
    if (!object) {
        // Avoid constructing an object for a rejected ordinary placement.
        auto created = construct_object_(*config, parameters);
        if (!created)
            return created;
        object = std::move(*created);
    }
    if (auto positioned = object->set_tile_position(wrapped); !positioned)
        return std::unexpected(std::move(positioned.error()));
    object->set_direction(direction);
    if (placement == Placement::Immediate)
        object->placementOrientation_ = *index;
    return object;
}

namespace {

std::expected<ItemDescriptor, StarException> read_break_drop(Json const& choice) {
    auto name = choice.get<String>(0);
    if (!name)
        return std::unexpected(std::move(name.error()));
    auto count = choice.get<std::uint64_t>(1);
    if (!count)
        return std::unexpected(std::move(count.error()));
    auto parameters = json_detail::require_index(choice, 2);
    if (!parameters)
        return std::unexpected(
            json_diagnostic::child<JsonObject>(std::move(parameters.error()), choice, 2u));
    if (auto object = parameters->get().object_ref(); !object)
        return std::unexpected(
            json_diagnostic::child<JsonObject>(std::move(object.error()), choice, 2u));
    return ItemDescriptor::create(std::move(*name), static_cast<std::size_t>(*count),
                                  parameters->get());
}

std::expected<EntityDamageTeam, StarException> read_object_damage_team(Json const& value) {
    using namespace json_fields;
    constexpr auto FIELDS =
        json_read_schema(read_defaulted("type", &EntityDamageTeam::type, TeamType::Environment,
                                        [](Json const& input) {
                                            return input.as<String>().and_then(
                                                [](String const& name)
                                                    -> std::expected<TeamType, StarException> {
                                                    return enum_value<TEAM_TYPE_NAMES>(name);
                                                });
                                        }),
                         read_defaulted("team", &EntityDamageTeam::team, TeamNumber{},
                                        [](Json const& input) {
                                            return input.as<std::uint64_t>().transform(
                                                [](std::uint64_t number) {
                                                    return static_cast<TeamNumber>(number);
                                                });
                                        }));
    EntityDamageTeam team;
    if (auto read = FIELDS.read_into(value, team); !read)
        return std::unexpected(std::move(read.error()));
    return team;
}

std::expected<void, StarException> read_object_lighting(RandomService& random, Json const& config,
                                                        ObjectConfig& object) {
    using namespace json_fields;
    std::optional<Color> singleColor;
    if (auto read = read_fields(config, if_present("lightColor", singleColor, json_decode<Color>));
        !read)
        return read;
    if (singleColor)
        object.lightColors["default"] = *singleColor;
    else if (auto read = read_fields(config, if_present("lightColors", object.lightColors)); !read)
        return read;

    auto type = parse_light_type(config);
    if (!type)
        return std::unexpected(std::move(type.error()));
    object.lightType = *type;
    std::optional<float> period;
    constexpr auto BEAM =
        json_read_schema(read_defaulted("pointBeam", &ObjectConfig::pointBeam, 0.0f),
                         read_defaulted("beamAmbience", &ObjectConfig::beamAmbience, 0.0f));
    if (auto read = BEAM.read_into(config, object); !read)
        return read;
    if (auto read = read_fields(config, if_present("flickerPeriod", period, json_decode<float>));
        !read)
        return read;
    if (period) {
        struct Flicker {
            float minimum, maximum, periodVariance, intensityVariance;
        } settings;
        constexpr auto FLICKER_FIELDS =
            json_read_schema(read_defaulted("flickerMinIntensity", &Flicker::minimum, 0.0f),
                             read_defaulted("flickerMaxIntensity", &Flicker::maximum, 0.0f),
                             read_defaulted("flickerPeriodVariance", &Flicker::periodVariance,
                                            0.0f),
                             read_defaulted("flickerIntensityVariance", &Flicker::intensityVariance,
                                            0.0f));
        if (auto read = FLICKER_FIELDS.read_into(config, settings); !read)
            return read;
        auto flicker =
            PeriodicFunction<float>::create(random, *period, settings.minimum, settings.maximum,
                                            settings.periodVariance, settings.intensityVariance);
        if (!flicker)
            return std::unexpected(
                ObjectException("Invalid object light flicker settings", flicker.error()));
        object.lightFlickering = *flicker;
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
        using namespace json_fields;
        auto objectConfig = std::make_shared<ObjectConfig>();
        objectConfig->path = path;
        objectConfig->origin = assets->origin(path);
        AssetReferenceScope reference(objectConfig->origin);
        objectConfig->config = std::move(*configResult);
        auto const& config = objectConfig->config;
        constexpr auto RELATIVE_PATHS = [](Json const& value, String const& base) {
            auto paths = value.as<StringList>();
            if (paths) {
                for (auto& entry : *paths)
                    entry = AssetPath::relative_to(base, entry);
            }
            return paths;
        };
        constexpr auto IDENTITY =
            json_read_schema(read_required("objectName", &ObjectConfig::name),
                             read_defaulted("objectType", &ObjectConfig::type,
                                            std::string_view("object")),
                             read_defaulted("race", &ObjectConfig::race,
                                            std::string_view("generic")),
                             read_defaulted("category", &ObjectConfig::category,
                                            std::string_view("other")),
                             read_if_present("colonyTags", &ObjectConfig::colonyTags),
                             read_if_present("scripts", &ObjectConfig::scripts, RELATIVE_PATHS),
                             read_if_present("animationScripts", &ObjectConfig::animationScripts,
                                             RELATIVE_PATHS),
                             read_defaulted("price", &ObjectConfig::price, 0u,
                                            json_decode<std::int64_t>),
                             read_defaulted("hasObjectItem", &ObjectConfig::hasObjectItem, true),
                             read_defaulted("scannable", &ObjectConfig::scannable, true));
        if (auto read = IDENTITY.read_into(config, *objectConfig, path); !read)
            return std::unexpected(std::move(read.error()));
        if (objectConfig->price == 0)
            objectConfig->price = 1;
        if (objectConfig->hasObjectItem) {
            auto printable = config.get<bool>("printable", objectConfig->scannable);
            if (!printable)
                return std::unexpected(std::move(printable.error()));
            objectConfig->printable = *printable;
        } else {
            objectConfig->printable = false;
        }

        constexpr auto BREAK_DROPS = [](Json const& options) {
            auto groups = json_to_list<List<ItemDescriptor>>(options, [](Json const& choices) {
                return json_to_list<ItemDescriptor>(choices, read_break_drop);
            });
            // Explicit empty break options mean always dropping nothing.
            if (groups && groups->empty())
                groups->push_back({});
            return groups;
        };
        constexpr auto SMASH_DROPS = [](Json const& options) {
            return json_to_list<List<ItemDescriptor>>(options, [](Json const& choices) {
                return json_to_list<ItemDescriptor>(choices, [](Json const& choice) {
                    return ItemDescriptor::create(choice);
                });
            });
        };
        constexpr auto DROPS =
            json_read_schema(read_defaulted("retainObjectParametersInItem",
                                            &ObjectConfig::retainObjectParametersInItem, false),
                             read_if_present("breakDropPool", &ObjectConfig::breakDropPool),
                             read_if_present("breakDropOptions", &ObjectConfig::breakDropOptions,
                                             BREAK_DROPS),
                             read_if_present("smashDropPool", &ObjectConfig::smashDropPool),
                             read_if_present("smashDropOptions", &ObjectConfig::smashDropOptions,
                                             SMASH_DROPS),
                             read_defaulted("smashSounds", &ObjectConfig::smashSoundOptions, {},
                                            RELATIVE_PATHS),
                             read_if_present("smashParticles", &ObjectConfig::smashParticles),
                             read_defaulted("smashable", &ObjectConfig::smashable, false),
                             read_defaulted("smashOnBreak", &ObjectConfig::smashOnBreak,
                                            [](ObjectConfig const& object) {
                                                return object.smashable;
                                            }),
                             read_defaulted("unbreakable", &ObjectConfig::unbreakable, false));
        if (auto read = DROPS.read_into(config, *objectConfig, path); !read)
            return std::unexpected(std::move(read.error()));
        if (objectConfig->unbreakable)
            objectConfig->smashable = false;
        auto damageTableSource =
            config.get("damageTable", "/objects/defaultParameters.config:damageTable");
        if (!damageTableSource)
            return std::unexpected(std::move(damageTableSource.error()));
        auto const& damageTablePath = damageTableSource->is_type(Json::Type::String)
                                          ? damageTableSource->string_ref()->get()
                                          : path;
        auto damageTable = assets->fetch_json(*damageTableSource);
        if (!damageTable)
            return std::unexpected(assets->with_asset_context(std::move(damageTable.error()),
                                                              damageTablePath,
                                                              "Loading object damage table"));
        std::optional<float> damageHealth;
        std::optional<std::uint64_t> harvestLevel;
        if (auto read = read_fields(config, optional("health", damageHealth),
                                    optional("harvestLevel", harvestLevel));
            !read)
            return std::unexpected(std::move(read.error()));
        auto tileDamage =
            TileDamageParameters::create(*assets, *damageTable, damageHealth, harvestLevel);
        if (!tileDamage)
            return std::unexpected(assets->with_asset_context(std::move(tileDamage.error()),
                                                              damageTablePath,
                                                              "Loading object damage table"));
        objectConfig->tileDamageParameters = std::move(*tileDamage);
        constexpr auto DAMAGE =
            json_read_schema(read_defaulted("damageShakeMagnitude",
                                            &ObjectConfig::damageShakeMagnitude, 0.2f),
                             read_defaulted("damageMaterialKind", &ObjectConfig::damageMaterialKind,
                                            std::string_view("solid")),
                             read_if_present("damageTeam", &ObjectConfig::damageTeam,
                                             read_object_damage_team));
        if (auto read = DAMAGE.read_into(config, *objectConfig); !read)
            return std::unexpected(std::move(read.error()));
        if (auto lighting = read_object_lighting(root.presentation_random(), config, *objectConfig);
            !lighting)
            return std::unexpected(std::move(lighting.error()));
        constexpr auto STATUS_EFFECTS = [](Json const& value) {
            return json_to_list<PersistentStatusEffect>(value, json_to_persistent_status_effect);
        };
        constexpr auto EFFECTS =
            json_read_schema(read_defaulted("soundEffect", &ObjectConfig::soundEffect, {}),
                             read_defaulted("soundEffectRangeMultiplier",
                                            &ObjectConfig::soundEffectRangeMultiplier, 1.0f),
                             read_defaulted("statusEffects", &ObjectConfig::statusEffects, {},
                                            STATUS_EFFECTS));
        if (auto read = EFFECTS.read_into(config, *objectConfig); !read)
            return std::unexpected(std::move(read.error()));
        auto touchDamage = parse_touch_damage(*assets, path, config);
        if (!touchDamage)
            return std::unexpected(std::move(touchDamage.error()));
        objectConfig->touchDamageConfig = std::move(*touchDamage);
        constexpr auto LIQUIDS =
            json_read_schema(read_optional("minimumLiquidLevel", &ObjectConfig::minimumLiquidLevel),
                             read_optional("maximumLiquidLevel", &ObjectConfig::maximumLiquidLevel),
                             read_defaulted("liquidCheckInterval",
                                            &ObjectConfig::liquidCheckInterval, 0.5f));
        if (auto read = LIQUIDS.read_into(config, *objectConfig); !read)
            return std::unexpected(std::move(read.error()));
        objectConfig->health = damageHealth.value_or(1.0f);

        auto readAnimation = [&](Json const& value) -> std::expected<Json, StarException> {
            if (!value.is_type(Json::Type::String))
                return value;
            auto animationPath = AssetPath::relative_to(path, value.string_ref()->get());
            auto animation = assets->json(animationPath);
            if (!animation)
                return std::unexpected(assets->with_asset_context(std::move(animation.error()),
                                                                  animationPath,
                                                                  "Loading object animation"));
            return animation;
        };
        auto animation = config.opt("animation");
        if (!animation)
            return std::unexpected(std::move(animation.error()));
        if (*animation) {
            auto base = readAnimation(**animation);
            if (!base)
                return std::unexpected(std::move(base.error()));
            objectConfig->animationConfig = std::move(*base);
            objectConfig->animationOrigin = assets->reference_origin(**animation, path);
            auto custom = config.opt("animationCustom");
            if (!custom)
                return std::unexpected(std::move(custom.error()));
            if (*custom) {
                auto patch = readAnimation(**custom);
                if (!patch)
                    return std::unexpected(std::move(patch.error()));
                objectConfig->animationConfig = json_merge(objectConfig->animationConfig, *patch);
            }
        }
        auto settings = json_detail::require_field(config, "orientations");
        if (!settings)
            return std::unexpected(std::move(settings.error()));
        auto orientations =
            parse_orientations_impl_(root, inputs, path, settings->get(), config, true, {});
        if (!orientations)
            return std::unexpected(std::move(orientations.error()));
        objectConfig->orientations = std::move(*orientations);
        // Keep compatibility with base-level particle emitter specifications.
        List<ObjectOrientation::ParticleEmissionEntry> particleEmitters;
        if (auto emitters = read_particle_emitters(root, path, config, particleEmitters); !emitters)
            return std::unexpected(std::move(emitters.error()));
        for (auto const& orientation : objectConfig->orientations)
            orientation->particleEmitters.append_range(particleEmitters);
        constexpr auto PLACEMENT =
            json_read_schema(read_defaulted("rooting", &ObjectConfig::rooting, false),
                             read_defaulted("biomePlaced", &ObjectConfig::biomePlaced, false));
        if (auto read = PLACEMENT.read_into(config, *objectConfig); !read)
            return std::unexpected(std::move(read.error()));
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
    auto placementImage = parameters.query("placementImage", {});
    if (!placementImage)
        return std::unexpected(std::move(placementImage.error()));
    bool customImage = !placementImage->is_null();
    if (!customImage) {
        placementImage = config.config.query("placementImage", {});
        if (!placementImage)
            return std::unexpected(std::move(placementImage.error()));
    }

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
        auto image = placementImage->as<String>();
        if (!image)
            return std::unexpected(std::move(image.error()));
        if (direction == Direction::Left)
            *image += "?flipx";
        auto offset = json_merge_query_def("placementImagePosition", JsonArray{0, 0}, config.config,
                                           parameters)
                          .and_then(json_decode<Vec2F>);
        if (!offset)
            return std::unexpected(std::move(offset.error()));
        AssetReferenceScope reference(customImage ? nullptr : config.origin);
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
            image.referrer = layer.image_part().image.referrer;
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
