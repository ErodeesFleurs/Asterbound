import std;
import star.format;
import star.json;
import star.string;
import star.material_types;
import star.list;
import star.biome_placement;
import star.plant_database;
import star.spawn_type_database;
import star.biome;
import star.parallax;
import star.ambient;
import star.root;
import star.assets;

namespace Star {
namespace {

template <std::unsigned_integral T>
std::expected<T, StarException> stored_id(Json const& entry, std::string_view field) {
    // All MaterialId, ModId and MaterialHue values are exactly representable in a double.
    static_assert(std::numeric_limits<T>::digits <= std::numeric_limits<double>::digits);
    auto number = entry.as<double>();
    if (!number)
        return std::unexpected(std::move(number.error()));
    if (!(*number >= 0 && *number <= std::numeric_limits<T>::max()) ||
        std::trunc(*number) != *number)
        return std::unexpected(BiomeException::format("Invalid stored {}: {}", field, *number));
    return static_cast<T>(*number);
}

template <std::unsigned_integral T>
std::expected<T, StarException> stored_field(Json const& store, String const& field) {
    auto entry = store.get(field);
    if (!entry)
        return std::unexpected(std::move(entry.error()));
    return stored_id<T>(*entry, field.utf8());
}

std::expected<std::shared_ptr<AmbientNoisesDescription const>, StarException>
stored_ambient(Json const& store, String const& key) {
    auto config = store.opt(key);
    if (!config)
        return std::unexpected(std::move(config.error()));
    if (!*config)
        return {};
    auto description = AmbientNoisesDescription::create(**config);
    if (!description)
        return std::unexpected(std::move(description.error()));
    return std::make_shared<AmbientNoisesDescription const>(std::move(*description));
}

}  // namespace

std::expected<BiomePlaceables, StarException> BiomePlaceables::create(Assets const& assets,
                                                                      Json const& variant) {
    BiomePlaceables result;
    auto grass = stored_field<ModId>(variant, "grassMod");
    if (!grass)
        return std::unexpected(std::move(grass.error()));
    result.grassMod = *grass;
    auto density = variant.get<float>("grassModDensity");
    if (!density)
        return std::unexpected(std::move(density.error()));
    result.grassModDensity = *density;
    auto ceiling = stored_field<ModId>(variant, "ceilingGrassMod");
    if (!ceiling)
        return std::unexpected(std::move(ceiling.error()));
    result.ceilingGrassMod = *ceiling;
    auto ceilingDensity = variant.get<float>("ceilingGrassModDensity");
    if (!ceilingDensity)
        return std::unexpected(std::move(ceilingDensity.error()));
    result.ceilingGrassModDensity = *ceilingDensity;
    auto items = variant.get("itemDistributions").and_then(&Json::array_ptr);
    if (!items)
        return std::unexpected(std::move(items.error()));
    result.itemDistributions.reserve((*items)->size());
    for (auto const& item : **items) {
        auto distribution = BiomeItemDistribution::create(assets, item);
        if (!distribution)
            return std::unexpected(std::move(distribution.error()));
        result.itemDistributions.push_back(std::move(*distribution));
    }
    return result;
}

std::expected<Json, StarException> BiomePlaceables::to_json() const {
    JsonArray distributions;
    distributions.reserve(itemDistributions.size());
    for (auto const& distribution : itemDistributions) {
        auto json = distribution.to_json();
        if (!json)
            return std::unexpected(std::move(json.error()));
        distributions.push_back(std::move(*json));
    }
    return JsonObject{{"grassMod", grassMod},
                      {"grassModDensity", grassModDensity},
                      {"ceilingGrassMod", ceilingGrassMod},
                      {"ceilingGrassModDensity", ceilingGrassModDensity},
                      {"itemDistributions", std::move(distributions)}};
}

std::optional<std::reference_wrapper<TreeVariant const>> BiomePlaceables::first_tree() const& {
    for (auto const& distribution : itemDistributions)
        if (auto tree = distribution.first_tree())
            return tree;
    return {};
}

std::expected<Biome, StarException> Biome::create(Root& root, Json const& store) {
    Biome result;
    {
        auto value = store.get<String>("baseName");
        if (!value)
            return std::unexpected(std::move(value.error()));
        result.baseName = std::move(*value);
    }
    {
        auto value = store.get<String>("description");
        if (!value)
            return std::unexpected(std::move(value.error()));
        result.description = std::move(*value);
    }
    auto main = stored_field<MaterialId>(store, "mainBlock");
    if (!main)
        return std::unexpected(std::move(main.error()));
    result.mainBlock = *main;
    auto hue = store.get<float>("hueShift");
    if (!hue)
        return std::unexpected(std::move(hue.error()));
    result.hueShift = *hue;
    auto materialHue = stored_field<MaterialHue>(store, "materialHueShift");
    if (!materialHue)
        return std::unexpected(std::move(materialHue.error()));
    result.materialHueShift = *materialHue;
    auto blocks = store.get("subBlocks").and_then(&Json::array_ptr);
    if (!blocks)
        return std::unexpected(std::move(blocks.error()));
    result.subBlocks.reserve((*blocks)->size());
    for (auto const& entry : **blocks) {
        auto block = stored_id<MaterialId>(entry, "subBlocks");
        if (!block)
            return std::unexpected(std::move(block.error()));
        result.subBlocks.push_back(*block);
    }
    auto ores = store.get("ores").and_then(&Json::array_ptr);
    if (!ores)
        return std::unexpected(std::move(ores.error()));
    result.ores.reserve((*ores)->size());
    for (auto const& entry : **ores) {
        auto mod =
            entry.get(0).and_then([](Json const& id) { return stored_id<ModId>(id, "ores"); });
        if (!mod)
            return std::unexpected(std::move(mod.error()));
        auto density = entry.get<float>(1);
        if (!density)
            return std::unexpected(std::move(density.error()));
        result.ores.emplace_back(*mod, *density);
    }
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto readPlaceables = [&](String const& key) {
        return store.get(key).and_then(
            [&](Json const& config) { return BiomePlaceables::create(**assets, config); });
    };
    auto surface = readPlaceables("surfacePlaceables");
    if (!surface)
        return std::unexpected(std::move(surface.error()));
    result.surfacePlaceables = std::move(*surface);
    auto underground = readPlaceables("undergroundPlaceables");
    if (!underground)
        return std::unexpected(std::move(underground.error()));
    result.undergroundPlaceables = std::move(*underground);
    auto spawnConfig = store.opt("spawnProfile");
    if (!spawnConfig)
        return std::unexpected(std::move(spawnConfig.error()));
    if (*spawnConfig) {
        auto profile = SpawnProfile::create(**spawnConfig);
        if (!profile)
            return std::unexpected(std::move(profile.error()));
        result.spawnProfile = std::move(*profile);
    }
    auto parallaxConfig = store.opt("parallax");
    if (!parallaxConfig)
        return std::unexpected(std::move(parallaxConfig.error()));
    if (*parallaxConfig) {
        auto parsed = Parallax::create(root, **parallaxConfig);
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        result.parallax = std::move(*parsed);
    }
    auto ambient = stored_ambient(store, "ambientNoises");
    if (!ambient)
        return std::unexpected(std::move(ambient.error()));
    result.ambientNoises = std::move(*ambient);
    auto music = stored_ambient(store, "musicTrack");
    if (!music)
        return std::unexpected(std::move(music.error()));
    result.musicTrack = std::move(*music);
    return result;
}

std::expected<Json, StarException> Biome::to_json() const {
    auto surface = surfacePlaceables.to_json();
    if (!surface)
        return std::unexpected(std::move(surface.error()));
    auto underground = undergroundPlaceables.to_json();
    if (!underground)
        return std::unexpected(std::move(underground.error()));
    Json parallaxStore;
    if (parallax) {
        auto value = parallax->store();
        if (!value)
            return std::unexpected(std::move(value.error()));
        parallaxStore = std::move(*value);
    }
    return JsonObject{{"baseName", baseName},
                      {"description", description},
                      {"mainBlock", mainBlock},
                      {"subBlocks", subBlocks.transformed([](MaterialId id) { return Json(id); })},
                      {"ores", ores.transformed([](std::pair<ModId, float> const& ore) -> Json {
                           return JsonArray{ore.first, ore.second};
                       })},
                      {"hueShift", hueShift},
                      {"materialHueShift", materialHueShift},
                      {"surfacePlaceables", std::move(*surface)},
                      {"undergroundPlaceables", std::move(*underground)},
                      {"spawnProfile", spawnProfile.to_json()},
                      {"parallax", std::move(parallaxStore)},
                      {"ambientNoises", ambientNoises ? ambientNoises->to_json() : Json()},
                      {"musicTrack", musicTrack ? musicTrack->to_json() : Json()}};
}

}  // namespace Star
