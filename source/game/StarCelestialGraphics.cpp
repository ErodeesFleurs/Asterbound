import star.json_extra;
import star.json;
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
    auto image = parameters.get_parameter("smallImage").and_then([](Json const& value) {
        return value.to_string();
    });
    if (!image)
        return std::unexpected(std::move(image.error()));
    auto scale = parameters.get_parameter("smallImageScale").and_then([](Json const& value) {
        return value.to_float();
    });
    if (!scale)
        return std::unexpected(std::move(scale.error()));
    return List<std::pair<String, float>>{{std::move(*image), *scale}};
}

std::expected<List<std::pair<String, float>>, StarException>
CelestialGraphics::draw_system_central_body(CelestialParameters const& parameters) {
    auto image = parameters.get_parameter("image").and_then(
        [](Json const& value) { return value.to_string(); });
    if (!image)
        return std::unexpected(std::move(image.error()));
    auto scale = parameters.get_parameter("imageScale").and_then([](Json const& value) {
        return value.to_float();
    });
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
    auto type = celestialParameters.get_parameter("worldType").and_then([](Json const& value) {
        return value.to_string();
    });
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
        auto liquidImages = gfxConfig.get_string("liquidImages", "");
        if (!liquidImages)
            return std::unexpected(std::move(liquidImages.error()));
        auto baseImages = gfxConfig.get_string("baseImages", "");
        if (!baseImages)
            return std::unexpected(std::move(baseImages.error()));
        auto shadowImages = gfxConfig.get_string("shadowImages", "");
        if (!shadowImages)
            return std::unexpected(std::move(shadowImages.error()));
        auto baseCount = gfxConfig.get_int("baseCount", 0);
        if (!baseCount)
            return std::unexpected(std::move(baseCount.error()));
        auto dynamicsImages = gfxConfig.get_string("dynamicsImages", "");
        if (!dynamicsImages)
            return std::unexpected(std::move(dynamicsImages.error()));
        auto imageScale =
            celestialParameters.get_parameter("imageScale", 1.0f).and_then([](Json const& value) {
                return value.to_float();
            });
        if (!imageScale)
            return std::unexpected(std::move(imageScale.error()));

        if (terrestrialParameters->primarySurfaceLiquid != EMPTY_LIQUID_ID &&
            !liquidImages->empty()) {
            auto liquidName =
                (*liquidsDatabase)->liquid_name(terrestrialParameters->primarySurfaceLiquid);
            if (!liquidName)
                return std::unexpected(std::move(liquidName.error()));
            auto image = liquidImages->replace("<liquid>", *liquidName);
            if (!image)
                return std::unexpected(std::move(image.error()));
            layers.push_back({std::move(*image), *imageScale});
        } else if (*baseCount > 0) {
            auto image = baseImages->replace("<biome>", terrestrialParameters->primaryBiome)
                             .and_then([&](String const& value) {
                                 return value.replace("<num>", Star::to_string(*baseCount));
                             });
            if (!image)
                return std::unexpected(std::move(image.error()));
            layers.push_back(
                {Star::format("{}?hueshift={}", *image, terrestrialParameters->hueShift),
                 *imageScale});
        }
        for (int i = 0; i < *baseCount; ++i) {
            auto baseImage = baseImages->replace("<num>", Star::to_string(*baseCount - i));
            if (!baseImage)
                return std::unexpected(std::move(baseImage.error()));
            String hueShiftString, dynamicMaskString;
            if (!dynamicsImages->empty()) {
                auto dynamic =
                    gfxConfig.get_array("dynamicsRange")
                        .and_then([&](JsonArray const& value) {
                            return celestialParameters.randomize_parameter_range(value, i);
                        })
                        .and_then([](Json const& value) { return value.to_int(); });
                if (!dynamic)
                    return std::unexpected(std::move(dynamic.error()));
                auto mask = dynamicsImages->replace("<num>", Star::to_string(*dynamic));
                if (!mask)
                    return std::unexpected(std::move(mask.error()));
                dynamicMaskString = "?addmask=" + *mask;
            }
            if (terrestrialParameters->hueShift != 0)
                hueShiftString = Star::format("?hueshift={}", terrestrialParameters->hueShift);
            layers.push_back({*baseImage + hueShiftString + dynamicMaskString, *imageScale});
        }
        if (!shadowImages->empty()) {
            auto number = gfxConfig.get_array("shadowNumber")
                              .and_then([&](JsonArray const& value) {
                                  return shadowParameters.randomize_parameter_range(value);
                              })
                              .and_then([](Json const& value) { return value.to_int(); });
            if (!number)
                return std::unexpected(std::move(number.error()));
            auto shadow = shadowImages->replace("<num>", Star::to_string(*number));
            if (!shadow)
                return std::unexpected(std::move(shadow.error()));
            layers.push_back({std::move(*shadow), *imageScale});
        }
    } else if (*type == "Asteroids") {
        auto maskImages =
            celestialParameters.get_parameter("maskImages").and_then([](Json const& value) {
                return value.to_string();
            });
        if (!maskImages)
            return std::unexpected(std::move(maskImages.error()));
        auto maskCount = celestialParameters.get_parameter("masks").and_then(
            [](Json const& value) { return value.to_int(); });
        if (!maskCount)
            return std::unexpected(std::move(maskCount.error()));
        auto dynamicsImages =
            celestialParameters.get_parameter("dynamicsImages").and_then([](Json const& value) {
                return value.to_string();
            });
        if (!dynamicsImages)
            return std::unexpected(std::move(dynamicsImages.error()));
        auto imageScale =
            celestialParameters.get_parameter("imageScale", 1.0f).and_then([](Json const& value) {
                return value.to_float();
            });
        if (!imageScale)
            return std::unexpected(std::move(imageScale.error()));
        for (int i = 0; i < *maskCount; ++i) {
            auto base = maskImages->replace("<num>", Star::to_string(*maskCount - i));
            if (!base)
                return std::unexpected(std::move(base.error()));
            auto number = celestialParameters.randomize_parameter_range("dynamicsRange", i)
                              .and_then([](Json const& value) { return value.to_int(); });
            if (!number)
                return std::unexpected(std::move(number.error()));
            auto mask = dynamicsImages->replace("<num>", Star::to_string(*number));
            if (!mask)
                return std::unexpected(std::move(mask.error()));
            layers.push_back({Star::format("{}?addmask={}", *base, *mask), *imageScale});
        }
    } else if (*type == "FloatingDungeon") {
        auto image = celestialParameters.get_parameter("image").and_then(
            [](Json const& value) { return value.to_string(); });
        if (!image)
            return std::unexpected(std::move(image.error()));
        auto imageScale =
            celestialParameters.get_parameter("imageScale", 1.0f).and_then([](Json const& value) {
                return value.to_float();
            });
        if (!imageScale)
            return std::unexpected(std::move(imageScale.error()));
        layers.push_back({std::move(*image), *imageScale});
        auto dynamicsImages =
            celestialParameters.get_parameter("dynamicsImages").and_then([](Json const& value) {
                return value.to_string();
            });
        if (!dynamicsImages)
            return std::unexpected(std::move(dynamicsImages.error()));
        if (!dynamicsImages->empty()) {
            auto number = celestialParameters.randomize_parameter_range("dynamicsRange")
                              .and_then([](Json const& value) { return value.to_int(); });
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
        auto baseImage = gfxConfig->get_string("baseImage", "");
        if (!baseImage)
            return std::unexpected(std::move(baseImage.error()));
        auto shadowImages = gfxConfig->get_string("shadowImages", "");
        if (!shadowImages)
            return std::unexpected(std::move(shadowImages.error()));
        auto dynamicsImages = gfxConfig->get_string("dynamicsImages", "");
        if (!dynamicsImages)
            return std::unexpected(std::move(dynamicsImages.error()));
        auto overlayImages = gfxConfig->get_string("overlayImages", "");
        if (!overlayImages)
            return std::unexpected(std::move(overlayImages.error()));
        auto overlayCount = gfxConfig->get_int("overlayCount", 0);
        if (!overlayCount)
            return std::unexpected(std::move(overlayCount.error()));
        auto imageScale =
            celestialParameters.get_parameter("imageScale", 1.0f).and_then([](Json const& value) {
                return value.to_float();
            });
        if (!imageScale)
            return std::unexpected(std::move(imageScale.error()));
        auto hueShift = gfxConfig->get_array("primaryHueShiftRange")
                            .and_then([&](JsonArray const& value) {
                                return celestialParameters.randomize_parameter_range(value);
                            })
                            .and_then([](Json const& value) { return value.to_float(); });
        if (!hueShift)
            return std::unexpected(std::move(hueShift.error()));
        if (!baseImage->empty())
            layers.push_back({Star::format("{}?hueshift={}", *baseImage, *hueShift), *imageScale});
        if (!overlayImages->empty()) {
            for (int i = 0; i < *overlayCount; ++i) {
                auto offset = gfxConfig->get_array("hueShiftOffsetRange")
                                  .and_then([&](JsonArray const& value) {
                                      return celestialParameters.randomize_parameter_range(value);
                                  })
                                  .and_then([](Json const& value) { return value.to_float(); });
                if (!offset)
                    return std::unexpected(std::move(offset.error()));
                *hueShift += *offset;
                auto number =
                    gfxConfig->get_array("dynamicsRange")
                        .and_then([&](JsonArray const& value) {
                            return celestialParameters.randomize_parameter_range(value, i);
                        })
                        .and_then([](Json const& value) { return value.to_int(); });
                if (!number)
                    return std::unexpected(std::move(number.error()));
                auto mask = dynamicsImages->replace("<num>", Star::to_string(*number));
                if (!mask)
                    return std::unexpected(std::move(mask.error()));
                auto overlay = overlayImages->replace("<num>", Star::to_string(i));
                if (!overlay)
                    return std::unexpected(std::move(overlay.error()));
                layers.push_back(
                    {Star::format("{}?hueshift={}?addmask={}", *overlay, *hueShift, *mask),
                     *imageScale});
            }
        }
        if (!shadowImages->empty()) {
            auto number = gfxConfig->get_array("shadowNumber")
                              .and_then([&](JsonArray const& value) {
                                  return shadowParameters.randomize_parameter_range(value);
                              })
                              .and_then([](Json const& value) { return value.to_int(); });
            if (!number)
                return std::unexpected(std::move(number.error()));
            auto shadow = shadowImages->replace("<num>", Star::to_string(*number));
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
    auto type = celestialParameters.get_parameter("worldType").and_then([](Json const& value) {
        return value.to_string();
    });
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
        auto baseImages = gfxConfig.get_string("baseImages");
        if (!baseImages)
            return std::unexpected(std::move(baseImages.error()));
        auto atmoTextures = gfxConfig.get_string("atmosphereTextures");
        if (!atmoTextures)
            return std::unexpected(std::move(atmoTextures.error()));
        auto shadowTextures = gfxConfig.get_string("shadowTextures");
        if (!shadowTextures)
            return std::unexpected(std::move(shadowTextures.error()));
        auto maskTextures = gfxConfig.get_string("maskTextures");
        if (!maskTextures)
            return std::unexpected(std::move(maskTextures.error()));
        auto liquidTextures = gfxConfig.get_string("liquidTextures");
        if (!liquidTextures)
            return std::unexpected(std::move(liquidTextures.error()));
        auto numMasks = gfxConfig.get("maskRange").and_then([](Json const& value) {
            return json_to_vec2i(value);
        });
        if (!numMasks)
            return std::unexpected(std::move(numMasks.error()));
        auto maskPerPlanetRange =
            gfxConfig.get("maskPerPlanetRange").and_then([](Json const& value) {
                return json_to_vec2i(value);
            });
        if (!maskPerPlanetRange)
            return std::unexpected(std::move(maskPerPlanetRange.error()));
        auto biomeHueShift =
            "?" + image_operation_to_string(
                      HueShiftImageOperation::hue_shift_degrees(terrestrialParameters->hueShift));
        if (terrestrialParameters->primarySurfaceLiquid != EMPTY_LIQUID_ID) {
            RandomSource random(celestialParameters.seed());
            auto count = random.uniform_int((*maskPerPlanetRange)[0], (*maskPerPlanetRange)[1]);
            if (!count)
                return std::unexpected(std::move(count.error()));
            List<int> masks;
            for (int i = 0; i < *count; ++i) {
                auto mask = random.uniform_int((*numMasks)[0], (*numMasks)[1]);
                if (!mask)
                    return std::unexpected(std::move(mask.error()));
                masks.push_back(*mask);
            }
            auto liquidName =
                (*liquidsDatabase)->liquid_name(terrestrialParameters->primarySurfaceLiquid);
            if (!liquidName)
                return std::unexpected(std::move(liquidName.error()));
            auto liquidBase = liquidTextures->replace("<liquid>", *liquidName).and_then(getLr);
            if (!liquidBase)
                return std::unexpected(std::move(liquidBase.error()));
            images.push_back(std::move(*liquidBase));
            StringList masksLeft, masksRight;
            for (auto mask : masks) {
                auto lr = maskTextures->replace("<mask>", Star::to_string(mask)).and_then(getLr);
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
            auto base = getLr(*baseImages + biomeHueShift);
            if (!base)
                return std::unexpected(std::move(base.error()));
            images.push_back({base->first + leftMask, base->second + rightMask});
        } else {
            auto base = getLr(*baseImages + biomeHueShift);
            if (!base)
                return std::unexpected(std::move(base.error()));
            images.push_back(std::move(*base));
        }
        auto atmosphere =
            celestialParameters.get_parameter("atmosphere", true).and_then([](Json const& value) {
                return value.to_bool();
            });
        if (!atmosphere)
            return std::unexpected(std::move(atmosphere.error()));
        if (*atmosphere) {
            auto atmo = getLr(*atmoTextures);
            if (!atmo)
                return std::unexpected(std::move(atmo.error()));
            images.push_back(std::move(*atmo));
        }
        auto shadow = getLr(*shadowTextures);
        if (!shadow)
            return std::unexpected(std::move(shadow.error()));
        images.push_back(std::move(*shadow));
    } else if (*type == "Asteroids") {
        auto image = (*assets)
                         ->json("/celestial.config:asteroidsHorizons")
                         .and_then([](Json const& value) { return value.to_string(); })
                         .and_then(getLr);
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
            auto image = horizons->get(dungeon->primaryDungeon)
                             .and_then([](Json const& value) { return value.to_string(); })
                             .and_then(getLr);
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
        return std::unexpected(std::move(positions.error()));
    return static_cast<int>(static_random_u32(parameters.seed(), "RadialNumber") % *positions);
}

std::expected<int, StarException> CelestialGraphics::planet_radial_positions(Root& root) {
    return root.assets()
        .and_then([](std::shared_ptr<Assets const> const& assets) {
            return assets->json("/celestial.config:planetRadialSlots");
        })
        .and_then([](Json const& value) { return value.to_int(); });
}

std::expected<int, StarException> CelestialGraphics::satellite_radial_positions(Root& root) {
    return root.assets()
        .and_then([](std::shared_ptr<Assets const> const& assets) {
            return assets->json("/celestial.config:satelliteRadialSlots");
        })
        .and_then([](Json const& value) { return value.to_int(); });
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
    auto count = (*assets)->json("/celestial.config:twinkleFrames").and_then([](Json const& value) {
        return value.to_double();
    });
    if (!count)
        return std::unexpected(std::move(count.error()));
    if (!is_finite(*count) || *count < 1 || *count > std::numeric_limits<int>::max() ||
        *count != std::trunc(*count))
        return std::unexpected(StarException("twinkleFrames must be a positive int"));
    auto scale = (*assets)->json("/celestial.config:twinkleScale").and_then([](Json const& value) {
        return value.to_float();
    });
    if (!scale)
        return std::unexpected(std::move(scale.error()));
    auto frames = (**parameters).get_parameter("twinkleFrames").and_then([](Json const& value) {
        return value.to_string();
    });
    if (!frames)
        return std::unexpected(std::move(frames.error()));
    auto duration =
        (**parameters).randomize_parameter_range("twinkleTime").and_then([](Json const& value) {
            return value.to_float();
        });
    if (!duration)
        return std::unexpected(std::move(duration.error()));
    auto finite = classify_finite(*duration, time);
    if (!finite[0] || *duration <= 0)
        return std::unexpected(StarException("twinkleTime must be finite and positive"));
    if (!finite[1])
        return std::unexpected(StarException("Twinkle animation time is not finite"));
    auto background =
        (**parameters).get_parameter("twinkleBackground").and_then([](Json const& value) {
            return value.to_string();
        });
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
