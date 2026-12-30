import star.json_extra;
import star.json;
import star.json_schema;
import star.vector;
import star.ordered_map;
import star.game_types;
import star.liquid_types;
import star.color;
import star.bi_map;
import star.random;
import star.weighted_pool;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.casting;
import star.lexical_cast;
import star.format;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.optional;
import star.string;

import star.celestial_coordinate;
import star.sky_types;
import star.animation;
import star.particle;
import star.weather_types;
import star.force_regions;
import star.world_parameters;
import star.celestial_parameters;
import star.celestial_types;
import star.celestial_graphics;
import star.tile_damage;
import star.plant_database;
import star.parallax;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;

import star.terrain_database;
import star.liquids_database;
import star.celestial_database;
import star.biome_database;

import star.static_random;
import star.math_common;
namespace Star {

std::expected<List<std::pair<String, float>>, StarException>
CelestialGraphics::draw_system_planetary_object(CelestialParameters const& parameters) {
    auto image = parameters.get_parameter("smallImage").and_then(&Json::as<String>);
    if (!image)
        return std::unexpected(std::move(image.error()));
    auto scale = parameters.get_parameter("smallImageScale").and_then(&Json::as<float>);
    if (!scale)
        return std::unexpected(std::move(scale.error()));
    return List<std::pair<String, float>>{{std::move(*image), *scale}};
}

std::expected<List<std::pair<String, float>>, StarException>
CelestialGraphics::draw_system_central_body(CelestialParameters const& parameters) {
    auto image = parameters.get_parameter("image").and_then(
        [](Json const& value) { return value.as<String>(); });
    if (!image)
        return std::unexpected(std::move(image.error()));
    auto scale = parameters.get_parameter("imageScale").and_then(&Json::as<float>);
    if (!scale)
        return std::unexpected(std::move(scale.error()));
    return List<std::pair<String, float>>{{std::move(*image), *scale}};
}

std::expected<List<std::pair<String, float>>, StarException> CelestialGraphics::draw_world(
    Root& root, CelestialParameters const& celestialParameters,
    std::optional<std::reference_wrapper<CelestialParameters const>> overrideShadowParameters) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto liquidsDatabase = root.content().get<LiquidsDatabase>();
    if (!liquidsDatabase)
        return std::unexpected(std::move(liquidsDatabase.error()));
    auto const& shadowParameters =
        overrideShadowParameters ? overrideShadowParameters->get() : celestialParameters;
    auto type = celestialParameters.get_parameter("worldType").and_then(&Json::as<String>);
    if (!type)
        return std::unexpected(std::move(type.error()));
    List<std::pair<String, float>> layers;

    if (*type == "Terrestrial") {
        auto terrestrialParameters =
            as<TerrestrialWorldParameters>(celestialParameters.visitable_parameters());
        if (!terrestrialParameters)
            return layers;
        auto graphics = (*assets)->json("/celestial.config:terrestrialGraphics");
        if (!graphics)
            return std::unexpected(std::move(graphics.error()));
        auto defaults = graphics->get("default");
        if (!defaults)
            return std::unexpected(std::move(defaults.error()));
        auto overrides = graphics->get(terrestrialParameters->typeName, JsonObject());
        if (!overrides)
            return std::unexpected(std::move(overrides.error()));
        auto gfxConfig = json_merge(*defaults, *overrides);
        struct Surface {
            String liquidImages;
            String baseImages;
            String shadowImages;
            std::int64_t baseCount;
            String dynamicsImages;
        } surface;
        constexpr auto SCHEMA =
            json_read_schema(json_fields::read_defaulted("liquidImages", &Surface::liquidImages),
                             json_fields::read_defaulted("baseImages", &Surface::baseImages),
                             json_fields::read_defaulted("shadowImages", &Surface::shadowImages),
                             json_fields::read_defaulted("baseCount", &Surface::baseCount),
                             json_fields::read_defaulted("dynamicsImages",
                                                         &Surface::dynamicsImages));
        if (auto read = SCHEMA.read_into(gfxConfig, surface); !read)
            return std::unexpected(std::move(read.error()));
        auto imageScale =
            celestialParameters.get_parameter("imageScale", 1.0f).and_then(&Json::as<float>);
        if (!imageScale)
            return std::unexpected(std::move(imageScale.error()));

        if (terrestrialParameters->primarySurfaceLiquid != EMPTY_LIQUID_ID &&
            !surface.liquidImages.empty()) {
            auto liquidName =
                (*liquidsDatabase)->liquid_name(terrestrialParameters->primarySurfaceLiquid);
            if (!liquidName)
                return std::unexpected(std::move(liquidName.error()));
            auto image = surface.liquidImages.replace("<liquid>", *liquidName);
            if (!image)
                return std::unexpected(std::move(image.error()));
            layers.push_back({std::move(*image), *imageScale});
        } else if (surface.baseCount > 0) {
            auto image = surface.baseImages.replace("<biome>", terrestrialParameters->primaryBiome)
                             .and_then([&](String const& value) {
                                 return value.replace("<num>", Star::to_string(surface.baseCount));
                             });
            if (!image)
                return std::unexpected(std::move(image.error()));
            layers.push_back(
                {Star::format("{}?hueshift={}", *image, terrestrialParameters->hueShift),
                 *imageScale});
        }
        for (int i = 0; i < surface.baseCount; ++i) {
            auto baseImage =
                surface.baseImages.replace("<num>", Star::to_string(surface.baseCount - i));
            if (!baseImage)
                return std::unexpected(std::move(baseImage.error()));
            String hueShiftString, dynamicMaskString;
            if (!surface.dynamicsImages.empty()) {
                auto dynamic =
                    gfxConfig.get<JsonArray>("dynamicsRange")
                        .and_then([&](JsonArray const& value) {
                            return celestialParameters.randomize_parameter_range(value, i);
                        })
                        .and_then(&Json::as<std::int64_t>);
                if (!dynamic)
                    return std::unexpected(std::move(dynamic.error()));
                auto mask = surface.dynamicsImages.replace("<num>", Star::to_string(*dynamic));
                if (!mask)
                    return std::unexpected(std::move(mask.error()));
                dynamicMaskString = "?addmask=" + *mask;
            }
            if (terrestrialParameters->hueShift != 0)
                hueShiftString = Star::format("?hueshift={}", terrestrialParameters->hueShift);
            layers.push_back({*baseImage + hueShiftString + dynamicMaskString, *imageScale});
        }
        if (!surface.shadowImages.empty()) {
            auto number = gfxConfig.get<JsonArray>("shadowNumber")
                              .and_then([&](JsonArray const& value) {
                                  return shadowParameters.randomize_parameter_range(value);
                              })
                              .and_then(&Json::as<std::int64_t>);
            if (!number)
                return std::unexpected(std::move(number.error()));
            auto shadow = surface.shadowImages.replace("<num>", Star::to_string(*number));
            if (!shadow)
                return std::unexpected(std::move(shadow.error()));
            layers.push_back({std::move(*shadow), *imageScale});
        }
    } else if (*type == "Asteroids") {
        auto maskImages =
            celestialParameters.get_parameter("maskImages").and_then(&Json::as<String>);
        if (!maskImages)
            return std::unexpected(std::move(maskImages.error()));
        auto maskCount = celestialParameters.get_parameter("masks").and_then(
            [](Json const& value) { return value.as<std::int64_t>(); });
        if (!maskCount)
            return std::unexpected(std::move(maskCount.error()));
        auto dynamicsImages =
            celestialParameters.get_parameter("dynamicsImages").and_then(&Json::as<String>);
        if (!dynamicsImages)
            return std::unexpected(std::move(dynamicsImages.error()));
        auto imageScale =
            celestialParameters.get_parameter("imageScale", 1.0f).and_then(&Json::as<float>);
        if (!imageScale)
            return std::unexpected(std::move(imageScale.error()));
        for (int i = 0; i < *maskCount; ++i) {
            auto base = maskImages->replace("<num>", Star::to_string(*maskCount - i));
            if (!base)
                return std::unexpected(std::move(base.error()));
            auto number = celestialParameters.randomize_parameter_range("dynamicsRange", i)
                              .and_then(&Json::as<std::int64_t>);
            if (!number)
                return std::unexpected(std::move(number.error()));
            auto mask = dynamicsImages->replace("<num>", Star::to_string(*number));
            if (!mask)
                return std::unexpected(std::move(mask.error()));
            layers.push_back({Star::format("{}?addmask={}", *base, *mask), *imageScale});
        }
    } else if (*type == "FloatingDungeon") {
        auto image = celestialParameters.get_parameter("image").and_then(
            [](Json const& value) { return value.as<String>(); });
        if (!image)
            return std::unexpected(std::move(image.error()));
        auto imageScale =
            celestialParameters.get_parameter("imageScale", 1.0f).and_then(&Json::as<float>);
        if (!imageScale)
            return std::unexpected(std::move(imageScale.error()));
        layers.push_back({std::move(*image), *imageScale});
        auto dynamicsImages =
            celestialParameters.get_parameter("dynamicsImages").and_then(&Json::as<String>);
        if (!dynamicsImages)
            return std::unexpected(std::move(dynamicsImages.error()));
        if (!dynamicsImages->empty()) {
            auto number = celestialParameters.randomize_parameter_range("dynamicsRange")
                              .and_then(&Json::as<std::int64_t>);
            if (!number)
                return std::unexpected(std::move(number.error()));
            auto dynamic = dynamicsImages->replace("<num>", Star::to_string(*number));
            if (!dynamic)
                return std::unexpected(std::move(dynamic.error()));
            layers.push_back({std::move(*dynamic), *imageScale});
        }
    } else if (*type == "GasGiant") {
        auto gfxConfig = (*assets)->json("/celestial.config:gasGiantGraphics");
        if (!gfxConfig)
            return std::unexpected(std::move(gfxConfig.error()));
        struct Giant {
            String baseImage;
            String shadowImages;
            String dynamicsImages;
            String overlayImages;
            std::int64_t overlayCount;
        } giant;
        constexpr auto SCHEMA =
            json_read_schema(json_fields::read_defaulted("baseImage", &Giant::baseImage),
                             json_fields::read_defaulted("shadowImages", &Giant::shadowImages),
                             json_fields::read_defaulted("dynamicsImages", &Giant::dynamicsImages),
                             json_fields::read_defaulted("overlayImages", &Giant::overlayImages),
                             json_fields::read_defaulted("overlayCount", &Giant::overlayCount));
        if (auto read = SCHEMA.read_into(*gfxConfig, giant); !read)
            return std::unexpected(std::move(read.error()));
        auto imageScale =
            celestialParameters.get_parameter("imageScale", 1.0f).and_then(&Json::as<float>);
        if (!imageScale)
            return std::unexpected(std::move(imageScale.error()));
        auto hueShift = gfxConfig->get<JsonArray>("primaryHueShiftRange")
                            .and_then([&](JsonArray const& value) {
                                return celestialParameters.randomize_parameter_range(value);
                            })
                            .and_then(&Json::as<float>);
        if (!hueShift)
            return std::unexpected(std::move(hueShift.error()));
        if (!giant.baseImage.empty())
            layers.push_back(
                {Star::format("{}?hueshift={}", giant.baseImage, *hueShift), *imageScale});
        if (!giant.overlayImages.empty()) {
            for (int i = 0; i < giant.overlayCount; ++i) {
                auto offset = gfxConfig->get<JsonArray>("hueShiftOffsetRange")
                                  .and_then([&](JsonArray const& value) {
                                      return celestialParameters.randomize_parameter_range(value);
                                  })
                                  .and_then(&Json::as<float>);
                if (!offset)
                    return std::unexpected(std::move(offset.error()));
                *hueShift += *offset;
                auto number =
                    gfxConfig->get<JsonArray>("dynamicsRange")
                        .and_then([&](JsonArray const& value) {
                            return celestialParameters.randomize_parameter_range(value, i);
                        })
                        .and_then(&Json::as<std::int64_t>);
                if (!number)
                    return std::unexpected(std::move(number.error()));
                auto mask = giant.dynamicsImages.replace("<num>", Star::to_string(*number));
                if (!mask)
                    return std::unexpected(std::move(mask.error()));
                auto overlay = giant.overlayImages.replace("<num>", Star::to_string(i));
                if (!overlay)
                    return std::unexpected(std::move(overlay.error()));
                layers.push_back(
                    {Star::format("{}?hueshift={}?addmask={}", *overlay, *hueShift, *mask),
                     *imageScale});
            }
        }
        if (!giant.shadowImages.empty()) {
            auto number = gfxConfig->get<JsonArray>("shadowNumber")
                              .and_then([&](JsonArray const& value) {
                                  return shadowParameters.randomize_parameter_range(value);
                              })
                              .and_then(&Json::as<std::int64_t>);
            if (!number)
                return std::unexpected(std::move(number.error()));
            auto shadow = giant.shadowImages.replace("<num>", Star::to_string(*number));
            if (!shadow)
                return std::unexpected(std::move(shadow.error()));
            layers.push_back({std::move(*shadow), *imageScale});
        }
    }
    return layers;
}

std::expected<List<std::pair<String, String>>, StarException>
CelestialGraphics::world_horizon_images(Root& root,
                                        CelestialParameters const& celestialParameters) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto liquidsDatabase = root.content().get<LiquidsDatabase>();
    if (!liquidsDatabase)
        return std::unexpected(std::move(liquidsDatabase.error()));
    auto getLr = [](String const& base) -> std::expected<std::pair<String, String>, StarException> {
        auto left = base.replace("<selector>", "l");
        if (!left)
            return std::unexpected(std::move(left.error()));
        auto right = base.replace("<selector>", "r");
        if (!right)
            return std::unexpected(std::move(right.error()));
        return std::pair<String, String>(std::move(*left), std::move(*right));
    };
    auto type = celestialParameters.get_parameter("worldType").and_then(&Json::as<String>);
    if (!type)
        return std::unexpected(std::move(type.error()));
    List<std::pair<String, String>> images;
    if (*type == "Terrestrial") {
        auto terrestrialParameters =
            as<TerrestrialWorldParameters>(celestialParameters.visitable_parameters());
        if (!terrestrialParameters)
            return images;
        auto graphics = (*assets)->json("/celestial.config:terrestrialHorizonGraphics");
        if (!graphics)
            return std::unexpected(std::move(graphics.error()));
        auto defaults = graphics->get("default");
        if (!defaults)
            return std::unexpected(std::move(defaults.error()));
        auto overrides = graphics->get(terrestrialParameters->typeName, JsonObject());
        if (!overrides)
            return std::unexpected(std::move(overrides.error()));
        auto gfxConfig = json_merge(*defaults, *overrides);
        struct Horizon {
            String base;
            String atmosphere;
            String shadow;
            String mask;
            String liquid;
            Vec2I masks;
            Vec2I perPlanet;
        } textures;
        constexpr auto SCHEMA =
            json_read_schema(json_fields::read_required("baseImages", &Horizon::base),
                             json_fields::read_required("atmosphereTextures", &Horizon::atmosphere),
                             json_fields::read_required("shadowTextures", &Horizon::shadow),
                             json_fields::read_required("maskTextures", &Horizon::mask),
                             json_fields::read_required("liquidTextures", &Horizon::liquid),
                             json_fields::read_required("maskRange", &Horizon::masks),
                             json_fields::read_required("maskPerPlanetRange", &Horizon::perPlanet));
        if (auto read = SCHEMA.read_into(gfxConfig, textures); !read)
            return std::unexpected(std::move(read.error()));
        auto biomeHueShift =
            "?" + image_operation_to_string(
                      HueShiftImageOperation::hue_shift_degrees(terrestrialParameters->hueShift));
        if (terrestrialParameters->primarySurfaceLiquid != EMPTY_LIQUID_ID) {
            RandomSource random(celestialParameters.seed());
            auto count = random.uniform_int(textures.perPlanet[0], textures.perPlanet[1]);
            if (!count)
                return std::unexpected(std::move(count.error()));
            List<int> masks;
            for (int i = 0; i < *count; ++i) {
                auto mask = random.uniform_int(textures.masks[0], textures.masks[1]);
                if (!mask)
                    return std::unexpected(std::move(mask.error()));
                masks.push_back(static_cast<int>(*mask));
            }
            auto liquidName =
                (*liquidsDatabase)->liquid_name(terrestrialParameters->primarySurfaceLiquid);
            if (!liquidName)
                return std::unexpected(std::move(liquidName.error()));
            auto liquidBase = textures.liquid.replace("<liquid>", *liquidName).and_then(getLr);
            if (!liquidBase)
                return std::unexpected(std::move(liquidBase.error()));
            images.push_back(std::move(*liquidBase));
            StringList masksLeft, masksRight;
            for (auto mask : masks) {
                auto lr = textures.mask.replace("<mask>", Star::to_string(mask)).and_then(getLr);
                if (!lr)
                    return std::unexpected(std::move(lr.error()));
                masksLeft.push_back(std::move(lr->first));
                masksRight.push_back(std::move(lr->second));
            }
            String leftMask, rightMask;
            if (!masksLeft.empty())
                leftMask = "?" + image_operation_to_string(
                                     AlphaMaskImageOperation{AlphaMaskImageOperation::Additive,
                                                             masksLeft,
                                                             {0, 0}});
            if (!masksRight.empty())
                rightMask = "?" + image_operation_to_string(
                                      AlphaMaskImageOperation{AlphaMaskImageOperation::Additive,
                                                              masksRight,
                                                              {0, 0}});
            auto base = getLr(textures.base + biomeHueShift);
            if (!base)
                return std::unexpected(std::move(base.error()));
            images.push_back({base->first + leftMask, base->second + rightMask});
        } else {
            auto base = getLr(textures.base + biomeHueShift);
            if (!base)
                return std::unexpected(std::move(base.error()));
            images.push_back(std::move(*base));
        }
        auto atmosphere =
            celestialParameters.get_parameter("atmosphere", true).and_then(&Json::as<bool>);
        if (!atmosphere)
            return std::unexpected(std::move(atmosphere.error()));
        if (*atmosphere) {
            auto atmo = getLr(textures.atmosphere);
            if (!atmo)
                return std::unexpected(std::move(atmo.error()));
            images.push_back(std::move(*atmo));
        }
        auto shadow = getLr(textures.shadow);
        if (!shadow)
            return std::unexpected(std::move(shadow.error()));
        images.push_back(std::move(*shadow));
    } else if (*type == "Asteroids") {
        auto image =
            (*assets)->json_as<String>("/celestial.config:asteroidsHorizons").and_then(getLr);
        if (!image)
            return std::unexpected(std::move(image.error()));
        images.push_back(std::move(*image));
    } else if (*type == "FloatingDungeon") {
        auto dungeon =
            as<FloatingDungeonWorldParameters>(celestialParameters.visitable_parameters());
        auto horizons = (*assets)->json("/celestial.config:floatingDungeonHorizons");
        if (!horizons)
            return std::unexpected(std::move(horizons.error()));
        auto contains = horizons->contains(dungeon->primaryDungeon);
        if (!contains)
            return std::unexpected(std::move(contains.error()));
        if (*contains) {
            auto image =
                horizons->get(dungeon->primaryDungeon).and_then(&Json::as<String>).and_then(getLr);
            if (!image)
                return std::unexpected(std::move(image.error()));
            images.push_back(std::move(*image));
        }
    }
    return images;
}

std::expected<int, StarException>
CelestialGraphics::world_radial_position(Root& root, CelestialParameters const& parameters) {
    if (!parameters.coordinate().is_planetary_body() &&
        !parameters.coordinate().is_satellite_body())
        return 0;
    auto positions = parameters.coordinate().is_planetary_body() ? planet_radial_positions(root)
                                                                 : satellite_radial_positions(root);
    if (!positions)
        return positions;
    return static_cast<int>(static_random_u32(parameters.seed(), "RadialNumber") % *positions);
}

std::expected<int, StarException> CelestialGraphics::planet_radial_positions(Root& root) {
    return root.assets().and_then([](std::shared_ptr<Assets const> const& assets) {
        return assets->json_as<std::int64_t>("/celestial.config:planetRadialSlots");
    });
}

std::expected<int, StarException> CelestialGraphics::satellite_radial_positions(Root& root) {
    return root.assets().and_then([](std::shared_ptr<Assets const> const& assets) {
        return assets->json_as<std::int64_t>("/celestial.config:satelliteRadialSlots");
    });
}

#pragma float_control(precise, on, push)
std::expected<List<std::pair<String, float>>, StarException>
CelestialGraphics::draw_system_twinkle(Root& root, CelestialDatabase& celestialDatabase,
                                       CelestialCoordinate const& system, double time) {
    auto parameters = celestialDatabase.parameters(system);
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    if (!*parameters)
        return List<std::pair<String, float>>();
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto count = (*assets)->json_as<double>("/celestial.config:twinkleFrames");
    if (!count)
        return std::unexpected(std::move(count.error()));
    if (!is_finite(*count) || *count < 1 || *count > std::numeric_limits<int>::max() ||
        *count != std::trunc(*count))
        return std::unexpected(StarException("twinkleFrames must be a positive int"));
    auto scale = (*assets)->json_as<float>("/celestial.config:twinkleScale");
    if (!scale)
        return std::unexpected(std::move(scale.error()));
    auto frames = (**parameters).get_parameter("twinkleFrames").and_then(&Json::as<String>);
    if (!frames)
        return std::unexpected(std::move(frames.error()));
    auto duration =
        (**parameters).randomize_parameter_range("twinkleTime").and_then(&Json::as<float>);
    if (!duration)
        return std::unexpected(std::move(duration.error()));
    auto finite = classify_finite(*duration, time);
    if (!finite[0] || *duration <= 0)
        return std::unexpected(StarException("twinkleTime must be finite and positive"));
    if (!finite[1])
        return std::unexpected(StarException("Twinkle animation time is not finite"));
    auto background = (**parameters).get_parameter("twinkleBackground").and_then(&Json::as<String>);
    if (!background)
        return std::unexpected(std::move(background.error()));
    double cycles = time / *duration;
    if (!is_finite(cycles))
        return std::unexpected(StarException("Twinkle animation phase is not finite"));
    double frame = std::fmod(cycles, 1.0) * *count;
    return List<std::pair<String, float>>{{std::move(*background), 1.0f},
                                          {Star::format("{}:{}", *frames, static_cast<int>(frame)),
                                           *scale}};
}
#pragma float_control(pop)

std::expected<List<std::pair<String, float>>, StarException>
CelestialGraphics::draw_system_planetary_object(CelestialDatabase& celestialDatabase,
                                                CelestialCoordinate const& coordinate) {
    auto parameters = celestialDatabase.parameters(coordinate);
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    if (*parameters)
        return draw_system_planetary_object(**parameters);
    return List<std::pair<String, float>>();
}

std::expected<List<std::pair<String, float>>, StarException>
CelestialGraphics::draw_system_central_body(CelestialDatabase& celestialDatabase,
                                            CelestialCoordinate const& coordinate) {
    auto parameters = celestialDatabase.parameters(coordinate);
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    if (*parameters)
        return draw_system_central_body(**parameters);
    return List<std::pair<String, float>>();
}

std::expected<List<std::pair<String, float>>, StarException>
CelestialGraphics::draw_world(Root& root, CelestialDatabase& celestialDatabase,
                              CelestialCoordinate const& coordinate) {
    auto parameters = celestialDatabase.parameters(coordinate);
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    if (!*parameters)
        return List<std::pair<String, float>>();
    if (coordinate.is_satellite_body()) {
        auto parent = coordinate.parent();
        if (!parent)
            return std::unexpected(std::move(parent.error()));
        auto shadow = celestialDatabase.parameters(*parent);
        if (!shadow)
            return std::unexpected(std::move(shadow.error()));
        if (*shadow)
            return draw_world(root, **parameters, std::cref(**shadow));
    }
    return draw_world(root, **parameters, std::nullopt);
}

std::expected<List<std::pair<String, String>>, StarException>
CelestialGraphics::world_horizon_images(Root& root, CelestialDatabase& celestialDatabase,
                                        CelestialCoordinate const& coordinate) {
    auto parameters = celestialDatabase.parameters(coordinate);
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    if (*parameters)
        return world_horizon_images(root, **parameters);
    return List<std::pair<String, String>>();
}

std::expected<int, StarException>
CelestialGraphics::world_radial_position(Root& root, CelestialDatabase& celestialDatabase,
                                         CelestialCoordinate const& coordinate) {
    auto parameters = celestialDatabase.parameters(coordinate);
    if (!parameters)
        return std::unexpected(std::move(parameters.error()));
    if (*parameters)
        return world_radial_position(root, **parameters);
    return 0;
}

}  // namespace Star
