import star.json;
import star.json_schema;
import star.json_codec;
import star.weighted_pool;
import star.json_extra;
import star.random;
import star.material_types;
import star.list;
import star.asset_path;
import std;
import star.resource_graph;
import star.string;
import star.map;
import star.format;
import star.plant_database;
import star.biome_placement;
import star.spawn_type_database;
import star.biome;
import star.weather_types;
import star.sky_types;
import star.assets;
import star.root;
import star.parallax;
import star.stored_functions;
import star.ambient;

import star.biome_database;
import star.material_database;

import star.static_random;
namespace Star {
namespace {

// Missing and explicit null have the same meaning for typed configuration defaults.
std::expected<std::shared_ptr<JsonArray const>, StarException> optional_array(Json const& config,
                                                                              String const& key) {
    auto entry = config.find(key);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    if (!*entry || (*entry)->get().is_null())
        return {};
    return (*entry)->get().array_ptr();
}

std::expected<std::optional<std::reference_wrapper<Json const>>, StarException>
optional_object(Json const& config, String const& key) {
    auto entry = config.find(key);
    if (!entry || !*entry)
        return entry;
    auto const& value = (*entry)->get();
    if (value.is_null())
        return {};
    // Preserve the typed accessor's diagnostic without copying its entire object.
    if (value.type() != Json::Type::Object)
        return std::unexpected(value.object_ptr().error());
    return entry;
}

std::expected<float, StarException> pick_hue_shift(Json const& config, std::uint64_t seed) {
    auto options = optional_array(config, "hueShiftOptions");
    if (!options)
        return std::unexpected(std::move(options.error()));
    if (!*options || (*options)->empty())
        return 0.0f;
    auto selected = static_random_u32(seed, "BiomeHueShift") % (*options)->size();
    float hue = 0;
    // Invalid unselected options still invalidate the configuration.
    for (std::size_t i = 0; i < (*options)->size(); ++i) {
        auto value = (**options)[i].as<float>();
        if (!value)
            return value;
        if (i == selected)
            hue = *value;
    }
    return hue;
}

template <typename Visitor>
requires std::invocable<Visitor&, String const&, float> &&
         std::same_as<std::invoke_result_t<Visitor&, String const&, float>,
                      std::expected<void, StarException>>
std::expected<void, StarException> visit_ores(Root& root, Json const& config, float threatLevel,
                                              Visitor&& visit) {
    auto distribution = config.find("ores");
    if (!distribution)
        return std::unexpected(std::move(distribution.error()));
    if (!*distribution || (*distribution)->get().is_null())
        return {};
    auto functions = root.content().get<FunctionDatabase>();
    if (!functions)
        return std::unexpected(std::move(functions.error()));
    auto function = (*functions)->config_function((*distribution)->get());
    if (!function)
        return std::unexpected(std::move(function.error()));
    auto entries = (*function)->get(threatLevel).and_then(&Json::iterate_array);
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    for (auto const& entry : *entries) {
        auto density = entry.get<float>(1);
        if (!density)
            return std::unexpected(std::move(density.error()));
        if (*density > 0) {
            auto name = entry.get(0).and_then(&Json::string_ptr);
            if (!name)
                return std::unexpected(std::move(name.error()));
            if (auto added = visit(**name, *density); !added)
                return added;
        }
    }
    return {};
}

std::expected<BiomePlaceables, StarException>
read_placeables(Root& root, MaterialDatabase const& materials, Json const& config,
                std::uint64_t seed, float biomeHueShift) {
    RandomSource random(seed);
    using namespace json_fields;
    struct Context {
        RandomSource& random;
        MaterialDatabase const& materials;
    } context{random, materials};
    constexpr auto PICK_MOD = [](Json const& value,
                                 Context& ctx) -> std::expected<ModId, StarException> {
        auto options = value.array_ptr();
        if (!options)
            return std::unexpected(std::move(options.error()));
        if ((*options)->empty())
            return NO_MOD_ID;
        auto choice = ctx.random.sample_ref(**options);
        if (!choice)
            return std::unexpected(std::move(choice.error()));
        auto name = choice->get().string_ptr();
        if (!name)
            return std::unexpected(std::move(name.error()));
        return ctx.materials.mod_id(**name);
    };
    constexpr auto SPEC =
        json_read_schema(read_defaulted("grassMod", &BiomePlaceables::grassMod, NO_MOD_ID,
                                        PICK_MOD),
                         read_defaulted("grassModDensity", &BiomePlaceables::grassModDensity, 0.0f),
                         read_defaulted("ceilingGrassMod", &BiomePlaceables::ceilingGrassMod,
                                        NO_MOD_ID, PICK_MOD),
                         read_defaulted("ceilingGrassModDensity",
                                        &BiomePlaceables::ceilingGrassModDensity, 0.0f));
    BiomePlaceables result;
    if (auto fields = SPEC.read_into(config, result, context); !fields)
        return std::unexpected(std::move(fields.error()));
    auto items = optional_array(config, "items");
    if (!items)
        return std::unexpected(std::move(items.error()));
    if (*items) {
        result.itemDistributions.reserve((*items)->size());
        for (auto const& item : **items) {
            auto distribution =
                BiomeItemDistribution::create(root, item, random.next_u64(), biomeHueShift);
            if (!distribution)
                return std::unexpected(std::move(distribution.error()));
            result.itemDistributions.push_back(std::move(*distribution));
        }
    }
    return result;
}

}  // namespace

std::expected<std::shared_ptr<BiomeDatabase>, StarException>
BiomeDatabase::create(ResourceInputs<BiomeDatabase> const& inputs, Root& root) {
    auto result = std::make_shared<BiomeDatabase>(ConstructionKey{}, root);
    auto const& assets = inputs.get<Assets>();
    auto scanFiles = [&](String const& type, ConfigMap& map) -> std::expected<void, StarException> {
        auto files = assets.scan_extension(type);
        if (!files)
            return std::unexpected(std::move(files.error()));
        if (auto queued = assets.queue_jsons(files->get()); !queued)
            return queued;
        for (auto const& file : files->get()) {
            auto const& path = file.string();
            auto readFile = [&]() -> std::expected<void, StarException> {
                auto parameters = assets.json(path);
                if (!parameters)
                    return std::unexpected(std::move(parameters.error()));
                if (parameters->is_null())
                    return {};
                auto name = parameters->get<String>("name");
                if (!name)
                    return std::unexpected(std::move(name.error()));
                auto [entry, added] =
                    map.try_emplace(std::move(*name), path, std::move(*parameters));
                if (!added)
                    return std::unexpected(BiomeException(
                        Star::format("Duplicate {} generator name '{}'", type, entry->first)));
                return {};
            };
            auto loaded = readFile();
            if (!loaded)
                return std::unexpected(assets.with_asset_context(std::move(loaded.error()), path,
                                                                 "Loading biome or weather"));
        }
        return {};
    };
    if (auto biomes = scanFiles("biome", result->biomes_); !biomes)
        return std::unexpected(std::move(biomes.error()));
    if (auto weathers = scanFiles("weather", result->weathers_); !weathers)
        return std::unexpected(std::move(weathers.error()));
    return result;
}

StringList BiomeDatabase::biome_names() const {
    return biomes_.keys();
}

std::expected<float, StarException> BiomeDatabase::biome_hue_shift(String const& biomeName,
                                                                   std::uint64_t seed) const {
    auto config = biomes_.get(biomeName);
    if (!config)
        return std::unexpected(std::move(config.error()));
    return pick_hue_shift(config->get().parameters, seed);
}

std::expected<bool, StarException> BiomeDatabase::biome_has_weather(String const& biomeName) const {
    auto config = biomes_.get(biomeName);
    if (!config)
        return std::unexpected(std::move(config.error()));
    return config->get().parameters.contains("weather");
}

std::expected<WeatherPool, StarException> BiomeDatabase::biome_weathers(String const& biomeName,
                                                                        std::uint64_t seed,
                                                                        float threatLevel) const {
    auto config = biomes_.get(biomeName);
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto weather = config->get().parameters.find("weather");
    if (!weather)
        return std::unexpected(std::move(weather.error()));
    if (!*weather)
        return WeatherPool();
    auto bin = binned_choice_from_json((*weather)->get(), threatLevel);
    if (!bin)
        return std::unexpected(std::move(bin.error()));
    if (bin->is_null())
        return WeatherPool();
    auto options = bin->array_ptr();
    if (!options)
        return std::unexpected(std::move(options.error()));
    if ((*options)->empty())
        return WeatherPool();
    auto path = static_random_from(**options, seed, "WeatherPool");
    if (!path)
        return std::unexpected(std::move(path.error()));
    auto assets = root_.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    return (*assets)->fetch_json(path->get()).and_then(&Json::as<WeightedPool<String>>);
}

std::expected<bool, StarException> BiomeDatabase::biome_is_airless(String const& biomeName) const {
    auto config = biomes_.get(biomeName);
    if (!config)
        return std::unexpected(std::move(config.error()));
    return config->get().parameters.get<bool>("airless", false);
}

std::expected<SkyColoring, StarException>
BiomeDatabase::biome_sky_coloring(String const& biomeName, std::uint64_t seed) const {
    auto config = biomes_.get(biomeName);
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto options = optional_array(config->get().parameters, "skyOptions");
    if (!options)
        return std::unexpected(std::move(options.error()));
    if (!*options)
        return SkyColoring();
    auto option = static_random_from(**options, seed, "BiomeSkyOption");
    if (!option)
        return std::unexpected(std::move(option.error()));
    return SkyColoring::create(option->get());
}

std::expected<String, StarException>
BiomeDatabase::biome_friendly_name(String const& biomeName) const {
    auto config = biomes_.get(biomeName);
    if (!config)
        return std::unexpected(std::move(config.error()));
    return config->get().parameters.get<String>("friendlyName");
}

std::expected<StringList, StarException>
BiomeDatabase::biome_status_effects(String const& biomeName) const {
    auto config = biomes_.get(biomeName);
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto effects = config->get().parameters.opt("statusEffects");
    if (!effects)
        return std::unexpected(std::move(effects.error()));
    if (*effects)
        return json_decode<StringList>(**effects);
    return StringList();
}

std::expected<StringList, StarException> BiomeDatabase::biome_ores(String const& biomeName,
                                                                   float threatLevel) const {
    StringList result;
    auto config = biomes_.get(biomeName);
    if (!config)
        return std::unexpected(std::move(config.error()));
    if (auto parsed =
            visit_ores(root_, config->get().parameters, threatLevel,
                       [&](String const& name, float) -> std::expected<void, StarException> {
                           result.push_back(name);
                           return {};
                       });
        !parsed)
        return std::unexpected(std::move(parsed.error()));
    return result;
}

StringList BiomeDatabase::weather_names() const {
    return weathers_.keys();
}

std::expected<WeatherType, StarException> BiomeDatabase::weather_type(String const& name) const {
    auto config = weathers_.find(name);
    if (config == weathers_.end())
        return std::unexpected(BiomeException(Star::format("No such weather type '{}'", name)));
    auto result = WeatherType::create(root_, config->second.parameters, config->second.path);
    if (!result && result.error().is<MapException>())
        return std::unexpected(
            BiomeException(Star::format("Required key not found in weather config {}",
                                        config->second.path),
                           result.error()));
    return result;
}

std::expected<std::shared_ptr<Biome>, StarException>
BiomeDatabase::create_biome(String const& biomeName, std::uint64_t seed, float verticalMidPoint,
                            float threatLevel) const {
    auto config = biomes_.find(biomeName);
    if (config == biomes_.end())
        return std::unexpected(BiomeException(Star::format("No such biome '{}'", biomeName)));
    auto materials = root_.content().get<MaterialDatabase>();
    if (!materials)
        return std::unexpected(std::move(materials.error()));
    auto parse = [&]() -> std::expected<std::shared_ptr<Biome>, StarException> {
        RandomSource random(seed);
        auto const& parameters = config->second.parameters;
        auto biome = std::make_shared<Biome>();
        auto hue = pick_hue_shift(parameters, seed);
        if (!hue)
            return std::unexpected(std::move(hue.error()));
        auto materialHue = material_hue_from_degrees(*hue);
        if (!materialHue)
            return std::unexpected(std::move(materialHue.error()));
        biome->hueShift = *hue;
        biome->materialHueShift = *materialHue;
        biome->baseName = biomeName;
        {
            auto value = parameters.get<String>("description", "");
            if (!value)
                return std::unexpected(std::move(value.error()));
            biome->description = std::move(*value);
        }
        auto main = parameters.opt<String>("mainBlock");
        if (!main)
            return std::unexpected(std::move(main.error()));
        if (*main) {
            auto value = (*materials)->material_id(**main);
            if (!value)
                return std::unexpected(std::move(value.error()));
            biome->mainBlock = *value;
        }
        auto subBlocks = optional_array(parameters, "subBlocks");
        if (!subBlocks)
            return std::unexpected(std::move(subBlocks.error()));
        if (*subBlocks) {
            biome->subBlocks.reserve((*subBlocks)->size());
            for (auto const& entry : **subBlocks) {
                auto name = entry.string_ptr();
                if (!name)
                    return std::unexpected(std::move(name.error()));
                auto id = (*materials)->material_id(**name);
                if (!id)
                    return std::unexpected(std::move(id.error()));
                biome->subBlocks.push_back(*id);
            }
        }
        if (auto ores = visit_ores(root_, parameters, threatLevel,
                                   [&](String const& name,
                                       float density) -> std::expected<void, StarException> {
                                       auto id = (*materials)->mod_id(name);
                                       if (!id)
                                           return std::unexpected(std::move(id.error()));
                                       biome->ores.emplace_back(*id, density);
                                       return {};
                                   });
            !ores)
            return std::unexpected(std::move(ores.error()));
        auto placeables = [&](String const& key) -> std::expected<BiomePlaceables, StarException> {
            auto value = optional_object(parameters, key);
            if (!value)
                return std::unexpected(std::move(value.error()));
            auto placementSeed = random.next_u64();
            if (!*value)
                return BiomePlaceables{};
            return read_placeables(root_, **materials, (*value)->get(), placementSeed, *hue);
        };
        auto surface = placeables("surfacePlaceables");
        if (!surface)
            return std::unexpected(std::move(surface.error()));
        biome->surfacePlaceables = std::move(*surface);
        auto underground = placeables("undergroundPlaceables");
        if (!underground)
            return std::unexpected(std::move(underground.error()));
        biome->undergroundPlaceables = std::move(*underground);
        auto parallax = parameters.opt<String>("parallax");
        if (!parallax)
            return std::unexpected(std::move(parallax.error()));
        if (*parallax) {
            auto path = AssetPath::relative_to(config->second.path, **parallax);
            auto tree = biome->surfacePlaceables.first_tree();
            auto value =
                Parallax::create(root_, path, seed, verticalMidPoint, *hue,
                                 tree.transform([](std::reference_wrapper<TreeVariant const> ref) {
                                     return ref.get();
                                 }));
            if (!value)
                return std::unexpected(std::move(value.error()));
            biome->parallax = std::move(*value);
        }
        auto ambient = [&](String const& key)
            -> std::expected<std::shared_ptr<AmbientNoisesDescription const>, StarException> {
            auto value = optional_object(parameters, key);
            if (!value)
                return std::unexpected(std::move(value.error()));
            if (!*value)
                return {};
            auto description =
                AmbientNoisesDescription::create((*value)->get(), config->second.path);
            if (!description)
                return std::unexpected(std::move(description.error()));
            return std::make_shared<AmbientNoisesDescription const>(std::move(*description));
        };
        auto music = ambient("musicTrack");
        if (!music)
            return std::unexpected(std::move(music.error()));
        biome->musicTrack = std::move(*music);
        auto noises = ambient("ambientNoises");
        if (!noises)
            return std::unexpected(std::move(noises.error()));
        biome->ambientNoises = std::move(*noises);
        auto spawnConfig = optional_object(parameters, "spawnProfile");
        if (!spawnConfig)
            return std::unexpected(std::move(spawnConfig.error()));
        if (*spawnConfig) {
            auto assets = root_.assets();
            if (!assets)
                return std::unexpected(std::move(assets.error()));
            auto value =
                construct_spawn_profile(*assets, (*spawnConfig)->get(), seed, spawnProfileCache_);
            if (!value)
                return std::unexpected(std::move(value.error()));
            biome->spawnProfile = std::move(*value);
        }
        return biome;
    };
    auto result = parse();
    if (!result)
        return std::unexpected(
            BiomeException(Star::format("Failed to parse biome: '{}'", biomeName), result.error()));
    return result;
}

std::expected<Json, StarException> BiomeDatabase::biome_config(String const& biomeName) const {
    auto config = biomes_.get(biomeName);
    if (!config)
        return std::unexpected(std::move(config.error()));
    return JsonObject{{"config", config->get().parameters},
                      {"name", biomeName},
                      {"path", config->get().path}};
}

}  // namespace Star
