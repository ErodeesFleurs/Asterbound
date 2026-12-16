import std;
import star.asset_path;
import star.assets;
import star.color;
import star.data_stream;
import star.data_stream_extra;
import star.directives;
import star.format;
import star.image_metadata_database;
import star.json;
import star.json_extra;
import star.lexical_cast;
import star.list;
import star.math_common;
import star.parallax;
import star.plant_database;
import star.random;
import star.root;
import star.string;
import star.vector;

namespace Star {

namespace {

std::unexpected<StarException> invalid_field(std::string_view field, std::string_view reason) {
    return std::unexpected(StarException::format("Parallax field '{}': {}", field, reason));
}

std::expected<void, StarException> read_animation(Json const& settings, ParallaxLayer& layer,
                                                  bool allowStaticZero) {
    auto count = settings.get_int("frameNumber", 1);
    if (!count)
        return std::unexpected(std::move(count.error()));
    if (*count < (allowStaticZero ? 0 : 1) || !std::in_range<int>(*count))
        return invalid_field("frameNumber", allowStaticZero ? "must be between 0 and INT_MAX"
                                                            : "must be between 1 and INT_MAX");
    auto offset = settings.get_int("frameOffset", 0);
    if (!offset)
        return std::unexpected(std::move(offset.error()));
    if (!std::in_range<int>(*offset))
        return invalid_field("frameOffset", "must fit in a signed int");
    auto cycle = settings.get_float("animationCycle", 1.0f);
    if (!cycle)
        return std::unexpected(std::move(cycle.error()));
    if (!is_finite(*cycle))
        return invalid_field("animationCycle", "must be finite");
    if (*count > 1 && !(*cycle / static_cast<float>(*count) > 0.0f))
        return invalid_field("animationCycle", "must give each frame a positive duration");

    layer.frameNumber = static_cast<unsigned>(*count);
    layer.frameOffset = static_cast<int>(*offset);
    layer.animationCycle = *cycle;
    return {};
}

std::expected<void, StarException> validate_parallax_value(Vec2F const& parallaxValue,
                                                           std::string_view field) {
    auto finite = classify_finite(parallaxValue[0], parallaxValue[1]);
    if (!finite[0] || !finite[1] || parallaxValue[0] == 0.0f || parallaxValue[1] == 0.0f)
        return invalid_field(field, "both components must be finite and nonzero");
    return {};
}

std::expected<void, StarException>
validate_layer_geometry(ParallaxLayer const& layer,
                        std::string_view offsetField = "parallaxOffset") {
    auto finite =
        classify_finite(layer.verticalOrigin, layer.zLevel, layer.parallaxOffset[0],
                        layer.parallaxOffset[1], layer.speed[0], layer.speed[1], layer.fadePercent);
    if (!finite[0])
        return invalid_field("verticalOrigin", "must be finite");
    if (!finite[1])
        return invalid_field("zLevel", "must be finite");
    if (!finite[2] || !finite[3])
        return invalid_field(offsetField, "both components must be finite");
    if (!finite[4] || !finite[5])
        return invalid_field("speed", "both components must be finite");
    if (!finite[6])
        return invalid_field("fadePercent", "must be finite");
    if (layer.tileLimitTop && !is_finite(*layer.tileLimitTop))
        return invalid_field("tileLimitTop", "must be finite");
    if (layer.tileLimitBottom && !is_finite(*layer.tileLimitBottom))
        return invalid_field("tileLimitBottom", "must be finite");
    if (layer.windSpeedMultiplier && !is_finite(*layer.windSpeedMultiplier))
        return invalid_field("windSpeedMultiplier", "must be finite");
    return {};
}

std::expected<Vec2F, StarException> read_speed(Json const& setting) {
    if (!setting.is_type(Json::Type::Array)) {
        auto speed = setting.to_float();
        if (!speed)
            return std::unexpected(std::move(speed.error()));
        return Vec2F(*speed, 0.0f);
    }
    auto x = setting.get_float(0);
    if (!x)
        return std::unexpected(std::move(x.error()));
    auto y = setting.get_float(1);
    if (!y)
        return std::unexpected(std::move(y.error()));
    return Vec2F(*x, *y);
}

void sort_layers(ParallaxLayers& layers) {
    std::stable_sort(layers.begin(), layers.end(),
                     [](ParallaxLayer const& a, ParallaxLayer const& b) {
                         return a.zLevel > b.zLevel;
                     });
}

template <typename Layer>
requires std::same_as<std::remove_const_t<Layer>, ParallaxLayer>
auto legacy_wire_fields(Layer& layer) {
    return std::tie(layer.textures, layer.directives, layer.alpha, layer.parallaxValue,
                    layer.repeat, layer.tileLimitTop, layer.tileLimitBottom, layer.verticalOrigin,
                    layer.zLevel, layer.parallaxOffset, layer.timeOfDayCorrelation, layer.speed,
                    layer.followsWind, layer.windSpeedMultiplier, layer.unlit, layer.lightMapped,
                    layer.fadePercent);
}

}  // namespace

std::expected<ParallaxLayer, StarException> ParallaxLayer::create(Json const& store) {
    ParallaxLayer result;
    auto textures = store.get("textures");
    if (!textures)
        return std::unexpected(std::move(textures.error()));
    auto textureList = json_to_string_list(*textures);
    if (!textureList)
        return std::unexpected(std::move(textureList.error()));
    result.textures = std::move(*textureList);
    auto directives = store.get_string("directives");
    if (!directives)
        return std::unexpected(std::move(directives.error()));
    result.directives = std::move(*directives);

    // Existing saves with zero frames were rendered as static layers.
    if (auto animation = read_animation(store, result, true); !animation)
        return std::unexpected(std::move(animation.error()));
    auto tileLimitTop = store.opt_float("tileLimitTop");
    if (!tileLimitTop)
        return std::unexpected(std::move(tileLimitTop.error()));
    result.tileLimitTop = *tileLimitTop;
    auto tileLimitBottom = store.opt_float("tileLimitBottom");
    if (!tileLimitBottom)
        return std::unexpected(std::move(tileLimitBottom.error()));
    result.tileLimitBottom = *tileLimitBottom;
    auto verticalOrigin = store.get_float("verticalOrigin");
    if (!verticalOrigin)
        return std::unexpected(std::move(verticalOrigin.error()));
    result.verticalOrigin = *verticalOrigin;
    auto zLevel = store.get_float("zLevel");
    if (!zLevel)
        return std::unexpected(std::move(zLevel.error()));
    result.zLevel = *zLevel;
    auto correlation = store.get_string("timeOfDayCorrelation");
    if (!correlation)
        return std::unexpected(std::move(correlation.error()));
    result.timeOfDayCorrelation = std::move(*correlation);
    auto followsWind = store.get_bool("followsWind", false);
    if (!followsWind)
        return std::unexpected(std::move(followsWind.error()));
    result.followsWind = *followsWind;
    auto windSpeedMultiplier = store.opt_float("windSpeedMultiplier");
    if (!windSpeedMultiplier)
        return std::unexpected(std::move(windSpeedMultiplier.error()));
    result.windSpeedMultiplier = *windSpeedMultiplier;
    auto unlit = store.get_bool("unlit");
    if (!unlit)
        return std::unexpected(std::move(unlit.error()));
    result.unlit = *unlit;
    auto lightMapped = store.get_bool("lightMapped");
    if (!lightMapped)
        return std::unexpected(std::move(lightMapped.error()));
    result.lightMapped = *lightMapped;
    auto fadePercent = store.get_float("fadePercent");
    if (!fadePercent)
        return std::unexpected(std::move(fadePercent.error()));
    result.fadePercent = *fadePercent;
    auto parallaxJson = store.get("parallaxValue");
    if (!parallaxJson)
        return std::unexpected(std::move(parallaxJson.error()));
    auto parallaxValue = json_to_vec2f(*parallaxJson);
    if (!parallaxValue)
        return std::unexpected(std::move(parallaxValue.error()));
    if (auto valid = validate_parallax_value(*parallaxValue, "parallaxValue"); !valid)
        return std::unexpected(std::move(valid.error()));
    result.parallaxValue = *parallaxValue;
    auto repeatJson = store.get("repeat");
    if (!repeatJson)
        return std::unexpected(std::move(repeatJson.error()));
    auto repeat = json_to_vec2b(*repeatJson);
    if (!repeat)
        return std::unexpected(std::move(repeat.error()));
    result.repeat = *repeat;
    auto offsetJson = store.get("parallaxOffset");
    if (!offsetJson)
        return std::unexpected(std::move(offsetJson.error()));
    auto offset = json_to_vec2f(*offsetJson);
    if (!offset)
        return std::unexpected(std::move(offset.error()));
    result.parallaxOffset = *offset;
    auto speedX = store.get_float("speed");
    if (!speedX)
        return std::unexpected(std::move(speedX.error()));
    auto speedY = store.get_float("speedY", 0.0f);
    if (!speedY)
        return std::unexpected(std::move(speedY.error()));
    result.speed = {*speedX, *speedY};
    if (auto valid = validate_layer_geometry(result); !valid)
        return std::unexpected(std::move(valid.error()));
    return result;
}

Json ParallaxLayer::store() const {
    return JsonObject{{"textures", json_from_string_list(textures)},
                      {"directives", directives.string()},
                      {"frameNumber", frameNumber},
                      {"frameOffset", frameOffset},
                      {"animationCycle", animationCycle},
                      {"parallaxValue", json_from_vec2f(parallaxValue)},
                      {"repeat", json_from_vec2b(repeat)},
                      {"tileLimitTop", json_from_optional(tileLimitTop)},
                      {"tileLimitBottom", json_from_optional(tileLimitBottom)},
                      {"verticalOrigin", verticalOrigin},
                      {"zLevel", zLevel},
                      {"parallaxOffset", json_from_vec2f(parallaxOffset)},
                      {"timeOfDayCorrelation", timeOfDayCorrelation},
                      {"speed", speed[0]},
                      {"speedY", speed[1]},
                      {"followsWind", followsWind},
                      {"windSpeedMultiplier", json_from_optional(windSpeedMultiplier)},
                      {"unlit", unlit},
                      {"lightMapped", lightMapped},
                      {"fadePercent", fadePercent}};
}

namespace {
void append_directive(Directives& directives, String operation) {
    auto prefix = directives.maybe_string();
    if (!prefix) {
        directives = std::move(operation);
        return;
    }
    auto const& text = prefix->get();
    String combined;
    combined.reserve(text.utf8_size() + operation.utf8_size() + 1);
    combined += text;
    combined += "?";
    combined += operation;
    directives = std::move(combined);
}
}  // namespace

std::expected<void, StarException> ParallaxLayer::fade_to_sky_color(Color const& skyColor) {
    if (fadePercent > 0) {
        auto hex = skyColor.to_hex().slice(0, 6);
        if (!hex)
            return std::unexpected(std::move(hex.error()));
        append_directive(directives, "fade=" + *hex + "=" + Star::to_string(fadePercent));
    }
    return {};
}

unsigned ParallaxLayer::animation_frame(double epochTime) const {
    if (frameNumber <= 1)
        return 0;
    auto finite = classify_finite(epochTime, animationCycle);
    if (!finite[0] || !finite[1])
        return 0;
    auto duration = animationCycle / static_cast<float>(frameNumber);
    if (!(duration > 0.0f))
        return 0;

    // Keep the original float frame boundaries and clamp negative elapsed time.
    auto elapsed = static_cast<float>(std::fmod(epochTime, static_cast<double>(animationCycle)));
    auto frame = static_cast<double>(elapsed / duration);
    auto count = static_cast<std::int64_t>(frameNumber);
    auto index = static_cast<std::int64_t>(std::clamp(frame, 0.0, static_cast<double>(count - 1)));
    auto shifted = (index + frameOffset) % count;
    return static_cast<unsigned>(shifted < 0 ? shifted + count : shifted);
}

std::expected<std::reference_wrapper<DataStream>, StarException> operator>>(DataStream& stream,
                                                                            ParallaxLayer& layer) {
    // The old wire has alpha but no animation. Replace the whole layer only on success.
    ParallaxLayer decoded;
    auto fields = legacy_wire_fields(decoded);
    auto read = stream >> fields;
    if (!read)
        return read;
    layer = std::move(decoded);
    return std::ref(stream);
}

std::expected<std::reference_wrapper<DataStream>, StarException>
operator<<(DataStream& stream, ParallaxLayer const& layer) {
    return stream << legacy_wire_fields(layer);
}

std::expected<std::shared_ptr<Parallax>, StarException>
Parallax::create(Root& root, String const& assetFile, std::uint64_t seed, float verticalOrigin,
                 float hueShift, std::optional<TreeVariant> parallaxTreeVariant) {
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json(assetFile);
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto assetError = [&](StarException error) {
        return std::unexpected(
            std::move(error).with_context(Star::format("Parallax asset '{}'", assetFile)));
    };

    auto origin = config->get_float("verticalOrigin", 0.0f);
    if (!origin)
        return assetError(std::move(origin.error()));
    verticalOrigin += *origin;
    auto finite = classify_finite(verticalOrigin, hueShift);
    if (!finite[0])
        return assetError(
            invalid_field("verticalOrigin", "combined origin must be finite").error());
    if (!finite[1])
        return assetError(invalid_field("hueShift", "must be finite").error());
    auto layersJson = config->get("layers");
    if (!layersJson)
        return assetError(std::move(layersJson.error()));
    auto layers = layersJson->array_ptr();
    if (!layers)
        return assetError(std::move(layers.error()));

    auto result = std::make_shared<Parallax>(ConstructionKey{}, root);
    result->seed_ = seed;
    result->verticalOrigin_ = verticalOrigin;
    result->parallaxTreeVariant_ = std::move(parallaxTreeVariant);
    result->hueShift_ = hueShift;
    result->imageDirectory_ = "/parallax/images/";

    RandomSource random(seed);
    std::shared_ptr<ImageMetadataDatabase const> imageMetadata;
    for (auto const& settings : **layers) {
        auto kind = settings.get_string("kind");
        if (!kind)
            return assetError(std::move(kind.error()));
        auto layerError = [&](StarException error) {
            return assetError(
                std::move(error).with_context(Star::format("Parallax layer '{}'", *kind)));
        };
        auto frequency = settings.get_float("frequency", 1.0f);
        if (!frequency)
            return layerError(std::move(frequency.error()));
        if (!is_finite(*frequency))
            return layerError(invalid_field("frequency", "must be finite").error());
        if (random.uniform_float() > *frequency)
            continue;
        if (auto built = result->build_layer_(settings, *kind, imageMetadata); !built)
            return layerError(std::move(built.error()));
    }
    sort_layers(result->layers_);
    return result;
}

std::expected<std::shared_ptr<Parallax>, StarException> Parallax::create(Root& root,
                                                                         Json const& store) {
    auto seed = store.get_uint("seed");
    if (!seed)
        return std::unexpected(std::move(seed.error()));
    auto verticalOrigin = store.get_float("verticalOrigin");
    if (!verticalOrigin)
        return std::unexpected(std::move(verticalOrigin.error()));
    auto hueShift = store.get_float("hueShift");
    if (!hueShift)
        return std::unexpected(std::move(hueShift.error()));
    auto finite = classify_finite(*verticalOrigin, *hueShift);
    if (!finite[0])
        return invalid_field("verticalOrigin", "must be finite");
    if (!finite[1])
        return invalid_field("hueShift", "must be finite");
    auto imageDirectory = store.get_string("imageDirectory");
    if (!imageDirectory)
        return std::unexpected(std::move(imageDirectory.error()));

    auto result = std::make_shared<Parallax>(ConstructionKey{}, root);
    result->seed_ = *seed;
    result->verticalOrigin_ = *verticalOrigin;
    result->hueShift_ = *hueShift;
    result->imageDirectory_ = std::move(*imageDirectory);
    auto tree = store.opt("parallaxTreeVariant");
    if (!tree)
        return std::unexpected(std::move(tree.error()));
    if (*tree) {
        auto assets = root.assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto variant = TreeVariant::create(**assets, **tree);
        if (!variant)
            return std::unexpected(std::move(variant.error()));
        result->parallaxTreeVariant_ = std::move(*variant);
    }
    auto layersJson = store.get("layers");
    if (!layersJson)
        return std::unexpected(std::move(layersJson.error()));
    auto layers = layersJson->array_ptr();
    if (!layers)
        return std::unexpected(std::move(layers.error()));
    result->layers_.reserve((*layers)->size());
    for (auto const& layer : **layers) {
        auto loaded = ParallaxLayer::create(layer);
        if (!loaded)
            return std::unexpected(std::move(loaded.error()));
        result->layers_.push_back(std::move(*loaded));
    }
    sort_layers(result->layers_);
    return result;
}

std::expected<Json, StarException> Parallax::store() const {
    Json tree;
    if (parallaxTreeVariant_) {
        auto stored = parallaxTreeVariant_->to_json();
        if (!stored)
            return std::unexpected(std::move(stored.error()));
        tree = std::move(*stored);
    }
    return JsonObject{{"seed", seed_},
                      {"verticalOrigin", verticalOrigin_},
                      {"parallaxTreeVariant", std::move(tree)},
                      {"hueShift", hueShift_},
                      {"imageDirectory", imageDirectory_},
                      {"layers", layers_.transformed(std::mem_fn(&ParallaxLayer::store))}};
}

std::expected<void, StarException> Parallax::fade_to_sky_color(Color const& skyColor) {
    for (auto& layer : layers_) {
        if (auto faded = layer.fade_to_sky_color(skyColor); !faded)
            return std::unexpected(std::move(faded.error()));
    }
    return {};
}

std::expected<std::shared_ptr<Parallax>, StarException>
Parallax::create_overlay(String const& assetFile) const {
    return create(root_, assetFile, seed_, verticalOrigin_, hueShift_, parallaxTreeVariant_);
}

ParallaxLayers const& Parallax::layers() const {
    return layers_;
}

std::expected<void, StarException>
Parallax::build_layer_(Json const& settings, String const& kind,
                       std::shared_ptr<ImageMetadataDatabase const>& imageMetadata) {
    auto isFoliage = kind.starts_with("foliage/");
    if (!isFoliage)
        return std::unexpected(std::move(isFoliage.error()));
    auto isStem = kind.starts_with("stem/");
    if (!isStem)
        return std::unexpected(std::move(isStem.error()));

    String texturePath;
    if (*isFoliage) {
        if (!parallaxTreeVariant_)
            return {};
        auto enabled = parallaxTreeVariant_->foliageSettings.get_bool("parallaxFoliage", false);
        if (!enabled)
            return std::unexpected(std::move(enabled.error()));
        if (!*enabled)
            return {};
        auto subdirectory = kind.replace("foliage/", "");
        if (!subdirectory)
            return std::unexpected(std::move(subdirectory.error()));
        texturePath = parallaxTreeVariant_->foliageDirectory + "parallax/" + *subdirectory + "/";
    } else if (*isStem) {
        if (!parallaxTreeVariant_)
            return {};
        auto subdirectory = kind.replace("stem/", "");
        if (!subdirectory)
            return std::unexpected(std::move(subdirectory.error()));
        texturePath = parallaxTreeVariant_->stemDirectory + "parallax/" + *subdirectory + "/";
    } else {
        texturePath = imageDirectory_ + kind + "/";
    }

    ParallaxLayer layer;
    if (auto animation = read_animation(settings, layer, false); !animation)
        return std::unexpected(std::move(animation.error()));

    auto baseCount = settings.get_int("baseCount", 1);
    if (!baseCount)
        return std::unexpected(std::move(baseCount.error()));
    if (*baseCount < 1 || !std::in_range<int>(*baseCount))
        return invalid_field("baseCount", "must be between 1 and INT_MAX");
    auto modCount = settings.get_int("modCount", 0);
    if (!modCount)
        return std::unexpected(std::move(modCount.error()));
    if (*modCount < 0 || !std::in_range<int>(*modCount))
        return invalid_field("modCount", "must be between 0 and INT_MAX");

    // Skipped configurations do not advance the layer seed. Draw even for
    // singleton ranges, so subsequent offsets and speeds retain their sequence.
    RandomSource random(seed_ + layers_.size());
    auto base = random.uniform_uint(static_cast<std::uint64_t>(*baseCount - 1)) + 1;
    auto mod = random.uniform_uint(static_cast<std::uint64_t>(*modCount));
    layer.textures.reserve(mod != 0 ? 2 : 1);
    layer.textures.push_back(
        AssetPath::relative_to(texturePath, "base/" + Star::to_string(base) + ".png"));
    if (mod != 0)
        layer.textures.push_back(
            AssetPath::relative_to(texturePath, "mod/" + Star::to_string(mod) + ".png"));

    auto parallax = settings.get("parallax");
    if (!parallax)
        return std::unexpected(std::move(parallax.error()));
    if (parallax->is_type(Json::Type::Array)) {
        auto value = json_to_vec2f(*parallax);
        if (!value)
            return std::unexpected(std::move(value.error()));
        layer.parallaxValue = *value;
    } else {
        auto value = parallax->to_float();
        if (!value)
            return std::unexpected(std::move(value.error()));
        layer.parallaxValue = Vec2F::filled(*value);
    }
    if (auto valid = validate_parallax_value(layer.parallaxValue, "parallax"); !valid)
        return std::unexpected(std::move(valid.error()));

    auto repeatY = settings.get_bool("repeatY", false);
    if (!repeatY)
        return std::unexpected(std::move(repeatY.error()));
    layer.repeat = {true, *repeatY};
    if (*repeatY) {
        auto top = settings.opt_float("tileLimitTop");
        if (!top)
            return std::unexpected(std::move(top.error()));
        layer.tileLimitTop = *top;
        auto bottom = settings.opt_float("tileLimitBottom");
        if (!bottom)
            return std::unexpected(std::move(bottom.error()));
        layer.tileLimitBottom = *bottom;
    }

    layer.verticalOrigin = verticalOrigin_;
    layer.zLevel = layer.parallaxValue.sum();
    auto offset = settings.find("offset");
    if (!offset)
        return std::unexpected(std::move(offset.error()));
    if (*offset && !(*offset)->get().is_null()) {
        auto const& components = (*offset)->get();
        auto x = components.get_float(0);
        if (!x)
            return std::unexpected(std::move(x.error()));
        auto y = components.get_float(1);
        if (!y)
            return std::unexpected(std::move(y.error()));
        layer.parallaxOffset = {*x, *y};
    }
    auto noRandomOffset = settings.get_bool("noRandomOffset", false);
    if (!noRandomOffset)
        return std::unexpected(std::move(noRandomOffset.error()));
    if (!*noRandomOffset) {
        if (!imageMetadata) {
            auto metadata = root_.content().get<ImageMetadataDatabase>();
            if (!metadata)
                return std::unexpected(std::move(metadata.error()));
            imageMetadata = std::move(*metadata);
        }
        auto size = imageMetadata->image_size(layer.textures[0]);
        if (!size)
            return std::unexpected(std::move(size.error()));
        layer.parallaxOffset[0] += random.uniform_uint((*size)[0]);
    }
    auto correlation = settings.get_string("timeOfDayCorrelation", "");
    if (!correlation)
        return std::unexpected(std::move(correlation.error()));
    layer.timeOfDayCorrelation = std::move(*correlation);

    auto minSpeedJson = settings.get("minSpeed", 0.0f);
    if (!minSpeedJson)
        return std::unexpected(std::move(minSpeedJson.error()));
    auto minSpeed = read_speed(*minSpeedJson);
    if (!minSpeed)
        return std::unexpected(std::move(minSpeed.error()));
    auto maxSpeedJson = settings.get("maxSpeed", 0.0f);
    if (!maxSpeedJson)
        return std::unexpected(std::move(maxSpeedJson.error()));
    auto maxSpeed = read_speed(*maxSpeedJson);
    if (!maxSpeed)
        return std::unexpected(std::move(maxSpeed.error()));
    auto speedX = random.uniform_float((*minSpeed)[0], (*maxSpeed)[0]);
    if (!speedX)
        return std::unexpected(std::move(speedX.error()));
    auto speedY = random.uniform_float((*minSpeed)[1], (*maxSpeed)[1]);
    if (!speedY)
        return std::unexpected(std::move(speedY.error()));
    layer.speed = {*speedX, *speedY};

    auto followsWind = settings.get_bool("followsWind", false);
    if (!followsWind)
        return std::unexpected(std::move(followsWind.error()));
    layer.followsWind = *followsWind;
    auto windSpeedMultiplier = settings.opt_float("windSpeedMultiplier");
    if (!windSpeedMultiplier)
        return std::unexpected(std::move(windSpeedMultiplier.error()));
    layer.windSpeedMultiplier = *windSpeedMultiplier;
    auto unlit = settings.get_bool("unlit", false);
    if (!unlit)
        return std::unexpected(std::move(unlit.error()));
    layer.unlit = *unlit;
    auto lightMapped = settings.get_bool("lightMapped", false);
    if (!lightMapped)
        return std::unexpected(std::move(lightMapped.error()));
    layer.lightMapped = *lightMapped;
    auto fadePercent = settings.get_float("fadePercent", 0.0f);
    if (!fadePercent)
        return std::unexpected(std::move(fadePercent.error()));
    layer.fadePercent = *fadePercent;
    if (auto valid = validate_layer_geometry(layer, "offset"); !valid)
        return std::unexpected(std::move(valid.error()));

    auto directives = settings.get_string("directives", "");
    if (!directives)
        return std::unexpected(std::move(directives.error()));
    layer.directives = std::move(*directives);
    if (*isFoliage) {
        append_directive(layer.directives,
                         String(
                             Star::format("hueshift={}", parallaxTreeVariant_->foliageHueShift)));
    } else if (*isStem) {
        append_directive(layer.directives,
                         String(Star::format("hueshift={}", parallaxTreeVariant_->stemHueShift)));
    } else {
        auto noHueShift = settings.get_bool("nohueshift", false);
        if (!noHueShift)
            return std::unexpected(std::move(noHueShift.error()));
        if (!*noHueShift)
            append_directive(layer.directives, String(Star::format("hueshift={}", hueShift_)));
    }

    layers_.push_back(std::move(layer));
    return {};
}

}  // namespace Star
