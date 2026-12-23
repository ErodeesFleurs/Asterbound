import std;
import star.string;
import star.list;
import star.json;
import star.json_codec;
import star.json_extra;
import star.format;
import star.asset_path;
import star.tile_damage;
import star.assets;
import star.resource_graph;
import star.plant;
import star.plant_database;

namespace Star {
class Root;

namespace {

template <typename Variant>
concept plant_variant = std::same_as<Variant, TreeVariant> || std::same_as<Variant, GrassVariant> ||
                        std::same_as<Variant, BushVariant>;

template <plant_variant Variant>
std::expected<void, StarException> read_stored_traits(Json const& store, Variant& variant) {
    auto descriptions = store.get("descriptions");
    if (!descriptions)
        return std::unexpected(std::move(descriptions.error()));
    auto ceiling = store.get<bool>("ceiling");
    if (!ceiling)
        return std::unexpected(std::move(ceiling.error()));
    auto ephemeral = store.get<bool>("ephemeral");
    if (!ephemeral)
        return std::unexpected(std::move(ephemeral.error()));
    variant.descriptions = std::move(*descriptions);
    variant.ceiling = *ceiling;
    variant.ephemeral = *ephemeral;
    return {};
}

std::expected<TileDamageParameters, StarException> read_stored_damage(Assets const& assets,
                                                                      Json const& store) {
    return store.get("tileDamageParameters").and_then([&](Json const& damage) {
        return TileDamageParameters::create(assets, damage);
    });
}

std::expected<Json, StarException>
resolve_descriptions(Json const& settings, String const& name,
                     std::optional<std::reference_wrapper<String const>> suffix = std::nullopt) {
    auto entries = settings.iterate_object();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    JsonObject descriptions;
    for (auto const& [key, value] : *entries) {
        auto localized = key.ends_with("Description");
        if (!localized)
            return std::unexpected(std::move(localized.error()));
        if (*localized)
            descriptions.insert(key, value);
    }
    auto text = settings.opt<String>("description");
    if (!text)
        return std::unexpected(std::move(text.error()));
    descriptions.insert("description", *text ? std::move(**text)
                                             : (suffix ? name + " with " + suffix->get() : name));
    return Json(std::move(descriptions));
}

std::expected<TileDamageParameters, StarException>
resolve_damage(Assets const& assets, Json const& settings, Json const& defaultTable) {
    auto table = settings.find("damageTable");
    if (!table)
        return std::unexpected(std::move(table.error()));
    auto health = settings.get<float>("health", 1.0f);
    if (!health)
        return std::unexpected(std::move(health.error()));
    return TileDamageParameters::create(assets, *table ? (*table)->get() : defaultTable, *health);
}

Json const& empty_plant_config() {
    static Json const empty(JsonObject{});
    return empty;
}

std::expected<Json, StarException> resolve_drop_config(Json const& settings) {
    auto drop = settings.find("dropConfig");
    if (!drop)
        return std::unexpected(std::move(drop.error()));
    if (*drop)
        return (*drop)->get();
    return empty_plant_config();
}

}  // namespace

std::expected<TreeVariant, StarException> TreeVariant::create(Assets const& assets,
                                                              Json const& store) {
    auto stemName = store.get<String>("stemName");
    if (!stemName)
        return std::unexpected(std::move(stemName.error()));
    auto foliageName = store.get<String>("foliageName");
    if (!foliageName)
        return std::unexpected(std::move(foliageName.error()));
    auto stemDirectory = store.get<String>("stemDirectory");
    if (!stemDirectory)
        return std::unexpected(std::move(stemDirectory.error()));
    auto stemSettings = store.get("stemSettings");
    if (!stemSettings)
        return std::unexpected(std::move(stemSettings.error()));
    auto stemHueShift = store.get<float>("stemHueShift");
    if (!stemHueShift)
        return std::unexpected(std::move(stemHueShift.error()));
    auto foliageDirectory = store.get<String>("foliageDirectory");
    if (!foliageDirectory)
        return std::unexpected(std::move(foliageDirectory.error()));
    auto foliageSettings = store.get("foliageSettings");
    if (!foliageSettings)
        return std::unexpected(std::move(foliageSettings.error()));
    auto foliageHueShift = store.get<float>("foliageHueShift");
    if (!foliageHueShift)
        return std::unexpected(std::move(foliageHueShift.error()));
    TreeVariant variant{
        .stemName = std::move(*stemName),
        .foliageName = std::move(*foliageName),
        .stemDirectory = std::move(*stemDirectory),
        .stemSettings = std::move(*stemSettings),
        .stemHueShift = *stemHueShift,
        .foliageDirectory = std::move(*foliageDirectory),
        .foliageSettings = std::move(*foliageSettings),
        .foliageHueShift = *foliageHueShift,
    };
    if (auto traits = read_stored_traits(store, variant); !traits)
        return std::unexpected(std::move(traits.error()));
    auto stemDropConfig = store.get("stemDropConfig");
    if (!stemDropConfig)
        return std::unexpected(std::move(stemDropConfig.error()));
    auto foliageDropConfig = store.get("foliageDropConfig");
    if (!foliageDropConfig)
        return std::unexpected(std::move(foliageDropConfig.error()));
    auto damage = read_stored_damage(assets, store);
    if (!damage)
        return std::unexpected(std::move(damage.error()));
    variant.stemDropConfig = std::move(*stemDropConfig);
    variant.foliageDropConfig = std::move(*foliageDropConfig);
    variant.tileDamageParameters = std::move(*damage);
    return variant;
}

std::expected<Json, StarException> TreeVariant::to_json() const {
    auto damage = tileDamageParameters.to_json();
    if (!damage)
        return std::unexpected(std::move(damage.error()));
    return JsonObject{
        {"stemName", stemName},
        {"foliageName", foliageName},
        {"stemDirectory", stemDirectory},
        {"stemSettings", stemSettings},
        {"stemHueShift", stemHueShift},
        {"foliageDirectory", foliageDirectory},
        {"foliageSettings", foliageSettings},
        {"foliageHueShift", foliageHueShift},
        {"descriptions", descriptions},
        {"ceiling", ceiling},
        {"ephemeral", ephemeral},
        {"stemDropConfig", stemDropConfig},
        {"foliageDropConfig", foliageDropConfig},
        {"tileDamageParameters", std::move(*damage)},
    };
}

std::expected<GrassVariant, StarException> GrassVariant::create(Assets const& assets,
                                                                Json const& store) {
    auto name = store.get<String>("name");
    if (!name)
        return std::unexpected(std::move(name.error()));
    auto directory = store.get<String>("directory");
    if (!directory)
        return std::unexpected(std::move(directory.error()));
    auto images = store.get<StringList>("images");
    if (!images)
        return std::unexpected(std::move(images.error()));
    auto hueShift = store.get<float>("hueShift");
    if (!hueShift)
        return std::unexpected(std::move(hueShift.error()));
    GrassVariant variant{
        .name = std::move(*name),
        .directory = std::move(*directory),
        .images = std::move(*images),
        .hueShift = *hueShift,
    };
    if (auto traits = read_stored_traits(store, variant); !traits)
        return std::unexpected(std::move(traits.error()));
    auto damage = read_stored_damage(assets, store);
    if (!damage)
        return std::unexpected(std::move(damage.error()));
    variant.tileDamageParameters = std::move(*damage);
    return variant;
}

std::expected<Json, StarException> GrassVariant::to_json() const {
    auto damage = tileDamageParameters.to_json();
    if (!damage)
        return std::unexpected(std::move(damage.error()));
    return JsonObject{{"name", name},
                      {"directory", directory},
                      {"images", json_from_string_list(images)},
                      {"hueShift", hueShift},
                      {"descriptions", descriptions},
                      {"ceiling", ceiling},
                      {"ephemeral", ephemeral},
                      {"tileDamageParameters", std::move(*damage)}};
}

std::expected<BushVariant, StarException> BushVariant::create(Assets const& assets,
                                                              Json const& store) {
    auto bushName = store.get<String>("bushName");
    if (!bushName)
        return std::unexpected(std::move(bushName.error()));
    auto modName = store.get<String>("modName");
    if (!modName)
        return std::unexpected(std::move(modName.error()));
    auto directory = store.get<String>("directory");
    if (!directory)
        return std::unexpected(std::move(directory.error()));
    auto shapeArray = store.get("shapes").and_then(&Json::array_ptr);
    if (!shapeArray)
        return std::unexpected(std::move(shapeArray.error()));
    List<BushShape> shapes;
    shapes.reserve((*shapeArray)->size());
    for (auto const& shape : **shapeArray) {
        auto image = shape.get<String>(0);
        if (!image)
            return std::unexpected(std::move(image.error()));
        auto mods = shape.get<StringList>(1);
        if (!mods)
            return std::unexpected(std::move(mods.error()));
        shapes.push_back({std::move(*image), std::move(*mods)});
    }
    auto baseHueShift = store.get<float>("baseHueShift");
    if (!baseHueShift)
        return std::unexpected(std::move(baseHueShift.error()));
    auto modHueShift = store.get<float>("modHueShift");
    if (!modHueShift)
        return std::unexpected(std::move(modHueShift.error()));
    BushVariant variant{
        .bushName = std::move(*bushName),
        .modName = std::move(*modName),
        .directory = std::move(*directory),
        .shapes = std::move(shapes),
        .baseHueShift = *baseHueShift,
        .modHueShift = *modHueShift,
    };
    if (auto traits = read_stored_traits(store, variant); !traits)
        return std::unexpected(std::move(traits.error()));
    auto damage = read_stored_damage(assets, store);
    if (!damage)
        return std::unexpected(std::move(damage.error()));
    variant.tileDamageParameters = std::move(*damage);
    return variant;
}

std::expected<Json, StarException> BushVariant::to_json() const {
    auto damage = tileDamageParameters.to_json();
    if (!damage)
        return std::unexpected(std::move(damage.error()));
    return JsonObject{{"bushName", bushName},
                      {"modName", modName},
                      {"directory", directory},
                      {"shapes", shapes.transformed([](BushShape const& shape) -> Json {
                           return JsonArray{shape.image, json_from_string_list(shape.mods)};
                       })},
                      {"baseHueShift", baseHueShift},
                      {"modHueShift", modHueShift},
                      {"descriptions", descriptions},
                      {"ceiling", ceiling},
                      {"ephemeral", ephemeral},
                      {"tileDamageParameters", std::move(*damage)}};
}

std::expected<std::shared_ptr<PlantDatabase>, StarException>
PlantDatabase::create(ResourceInputs<PlantDatabase> const& inputs, Root& root) {
    struct MakeShared final : PlantDatabase {
        MakeShared(ResourceInputs<PlantDatabase> const& inputs, Root& root)
            : PlantDatabase(inputs, root) {}
    };
    auto database = std::make_shared<MakeShared>(inputs, root);
    auto const& assets = inputs.get<Assets>();
    auto load = [&]() -> std::expected<void, StarException> {
        auto stems = assets.scan_extension("modularstem");
        if (!stems)
            return std::unexpected(std::move(stems.error()));
        auto foliages = assets.scan_extension("modularfoliage");
        if (!foliages)
            return std::unexpected(std::move(foliages.error()));
        auto grasses = assets.scan_extension("grass");
        if (!grasses)
            return std::unexpected(std::move(grasses.error()));
        auto bushes = assets.scan_extension("bush");
        if (!bushes)
            return std::unexpected(std::move(bushes.error()));
        for (auto const& files : {*stems, *foliages, *grasses, *bushes})
            if (auto queued = assets.queue_jsons(files.get()); !queued)
                return std::unexpected(std::move(queued.error()));
        using Kind = PlantDefinition::Kind;
        auto read = [&](CaseInsensitiveStringSet const& files, ConfigMap& configs,
                        std::optional<Kind> kind) -> std::expected<void, StarException> {
            for (auto const& scannedFile : files) {
                String const& file = scannedFile.string();
                auto loaded = [&]() -> std::expected<void, StarException> {
                    auto config = assets.json(file);
                    if (!config)
                        return std::unexpected(std::move(config.error()));
                    auto name = config->get<String>("name");
                    if (!name)
                        return std::unexpected(std::move(name.error()));
                    // The first path in the asset scan order wins a duplicate name.
                    // Settings are immutable and can share the asset's JSON storage.
                    std::shared_ptr<PlantDefinition const> definition;
                    if (kind)
                        definition =
                            std::make_shared<PlantDefinition const>(*kind, assets.origin(file),
                                                                    *kind == Kind::Tree ? String{}
                                                                                        : *name,
                                                                    String{});
                    configs.insert(std::move(*name),
                                   Config{AssetPath::directory(file), std::move(*config),
                                          std::move(definition)});
                    return {};
                }();
                if (!loaded)
                    return std::unexpected(
                        assets.with_asset_context(std::move(loaded.error()), file,
                                                  "Loading plant configuration"));
            }
            return {};
        };
        if (auto result = read(stems->get(), database->treeStemConfigs_, Kind::Tree); !result)
            return result;
        if (auto result = read(foliages->get(), database->treeFoliageConfigs_, std::nullopt);
            !result)
            return result;
        if (auto result = read(grasses->get(), database->grassConfigs_, Kind::Grass); !result)
            return result;
        return read(bushes->get(), database->bushConfigs_, Kind::Bush);
    }();
    if (!load)
        return std::unexpected(
            PlantDatabaseException("Error loading plant database", load.error()));
    return database;
}

std::expected<StringList, StarException> PlantDatabase::tree_stem_names(bool ceiling) const {
    StringList names;
    for (auto const& [name, config] : treeStemConfigs_) {
        auto isCeiling = config.settings.get<bool>("ceiling", false);
        if (!isCeiling)
            return std::unexpected(std::move(isCeiling.error()));
        if (*isCeiling == ceiling)
            names.push_back(name);
    }
    return names;
}

StringList PlantDatabase::tree_foliage_names() const {
    return treeFoliageConfigs_.keys();
}

std::expected<String, StarException> PlantDatabase::tree_stem_shape(String const& stemName) const {
    auto config = treeStemConfigs_.get(stemName);
    if (!config)
        return std::unexpected(std::move(config.error()));
    return config->get().settings.get<String>("shape");
}

std::expected<String, StarException>
PlantDatabase::tree_foliage_shape(String const& foliageName) const {
    auto config = treeFoliageConfigs_.get(foliageName);
    if (!config)
        return std::unexpected(std::move(config.error()));
    return config->get().settings.get<String>("shape");
}

std::optional<String> PlantDatabase::tree_stem_directory(String const& stemName) const {
    auto stem = treeStemConfigs_.find(stemName);
    if (stem != treeStemConfigs_.end())
        return stem->second.directory;
    return std::nullopt;
}

std::optional<String> PlantDatabase::tree_foliage_directory(String const& foliageName) const {
    auto foliage = treeFoliageConfigs_.find(foliageName);
    if (foliage != treeFoliageConfigs_.end())
        return foliage->second.directory;
    return std::nullopt;
}

std::expected<TreeVariant, StarException>
PlantDatabase::build_tree_variant(String const& stemName, float stemHueShift,
                                  String const& foliageName, float foliageHueShift) const {
    if (auto stem = treeStemConfigs_.find(stemName); stem != treeStemConfigs_.end()) {
        if (auto foliage = treeFoliageConfigs_.find(foliageName);
            foliage != treeFoliageConfigs_.end())
            return resolve_tree_variant_(stemName, stem->second, stemHueShift,
                                         FoliageSelection{foliageName, foliage->second,
                                                          foliageHueShift});
    }
    return std::unexpected(
        PlantDatabaseException::
            format("stemName '{}' or foliageName '{}' not found in plant database", stemName,
                   foliageName));
}

std::expected<TreeVariant, StarException>
PlantDatabase::build_tree_variant(String const& stemName, float stemHueShift) const {
    auto stem = treeStemConfigs_.find(stemName);
    if (stem == treeStemConfigs_.end())
        return std::unexpected(
            PlantDatabaseException::format("stemName '{}' not found in plant database", stemName));
    return resolve_tree_variant_(stemName, stem->second, stemHueShift, std::nullopt);
}

std::expected<TreeVariant, StarException>
PlantDatabase::resolve_tree_variant_(String const& stemName, Config const& stemConfig,
                                     float stemHueShift,
                                     std::optional<FoliageSelection> foliage) const {
    auto ceiling = stemConfig.settings.get<bool>("ceiling", false);
    if (!ceiling)
        return std::unexpected(std::move(ceiling.error()));
    auto stemDropConfig = resolve_drop_config(stemConfig.settings);
    if (!stemDropConfig)
        return std::unexpected(std::move(stemDropConfig.error()));

    TreeVariant variant;
    std::optional<std::reference_wrapper<String const>> foliageName;
    if (foliage) {
        auto const& [name, config, hueShift] = *foliage;
        auto foliageDropConfig = resolve_drop_config(config.settings);
        if (!foliageDropConfig)
            return std::unexpected(std::move(foliageDropConfig.error()));
        foliageName = std::cref(name);
        variant.foliageName = name;
        variant.foliageDirectory = config.directory;
        variant.foliageSettings = config.settings;
        variant.foliageHueShift = hueShift;
        variant.foliageDropConfig = std::move(*foliageDropConfig);
    } else {
        variant.foliageSettings = empty_plant_config();
        variant.foliageDropConfig = empty_plant_config();
    }

    auto descriptions = resolve_descriptions(stemConfig.settings, stemName, foliageName);
    if (!descriptions)
        return std::unexpected(std::move(descriptions.error()));
    // The two legacy asset fields are independent; only a tree with foliage uses allowsBlockPlacement.
    auto ephemeral = foliage ? stemConfig.settings.get<bool>("allowsBlockPlacement", false)
                             : stemConfig.settings.get<bool>("ephemeral", false);
    if (!ephemeral)
        return std::unexpected(std::move(ephemeral.error()));
    static Json const defaultDamageTable("/plants/treeDamage.config");
    auto damage = resolve_damage(*assets_, stemConfig.settings, defaultDamageTable);
    if (!damage)
        return std::unexpected(std::move(damage.error()));

    variant.stemName = stemName;
    variant.definition = stemConfig.definition;
    variant.stemDirectory = stemConfig.directory;
    variant.stemSettings = stemConfig.settings;
    variant.stemHueShift = stemHueShift;
    variant.ceiling = *ceiling;
    variant.stemDropConfig = std::move(*stemDropConfig);
    variant.descriptions = std::move(*descriptions);
    variant.ephemeral = *ephemeral;
    variant.tileDamageParameters = std::move(*damage);
    return variant;
}

std::expected<StringList, StarException> PlantDatabase::grass_names(bool ceiling) const {
    StringList names;
    for (auto const& [name, config] : grassConfigs_) {
        auto isCeiling = config.settings.get<bool>("ceiling", false);
        if (!isCeiling)
            return std::unexpected(std::move(isCeiling.error()));
        if (*isCeiling == ceiling)
            names.push_back(name);
    }
    return names;
}

std::expected<GrassVariant, StarException>
PlantDatabase::build_grass_variant(String const& name, float hueShift) const {
    auto entry = grassConfigs_.find(name);
    if (entry == grassConfigs_.end())
        return std::unexpected(
            PlantDatabaseException::format("grass '{}' not found in plant database", name));
    auto const& config = entry->second;
    auto images = config.settings.get<StringList>("images");
    if (!images)
        return std::unexpected(std::move(images.error()));
    auto ceiling = config.settings.get<bool>("ceiling", false);
    if (!ceiling)
        return std::unexpected(std::move(ceiling.error()));
    auto descriptions = resolve_descriptions(config.settings, name);
    if (!descriptions)
        return std::unexpected(std::move(descriptions.error()));
    auto ephemeral = config.settings.get<bool>("ephemeral", true);
    if (!ephemeral)
        return std::unexpected(std::move(ephemeral.error()));
    static Json const defaultDamageTable("/plants/grassDamage.config");
    auto damage = resolve_damage(*assets_, config.settings, defaultDamageTable);
    if (!damage)
        return std::unexpected(std::move(damage.error()));
    return GrassVariant{
        .name = name,
        .directory = config.directory,
        .images = std::move(*images),
        .hueShift = hueShift,
        .descriptions = std::move(*descriptions),
        .ceiling = *ceiling,
        .ephemeral = *ephemeral,
        .tileDamageParameters = std::move(*damage),
        .definition = config.definition,
    };
}

std::expected<StringList, StarException> PlantDatabase::bush_names(bool ceiling) const {
    StringList names;
    for (auto const& [name, config] : bushConfigs_) {
        auto isCeiling = config.settings.get<bool>("ceiling");
        if (!isCeiling)
            return std::unexpected(std::move(isCeiling.error()));
        if (*isCeiling == ceiling)
            names.push_back(name);
    }
    return names;
}

std::expected<StringList, StarException> PlantDatabase::bush_mods(String const& bushName) const {
    auto config = bushConfigs_.get(bushName);
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto mods = config->get().settings.find("mods");
    if (!mods)
        return std::unexpected(std::move(mods.error()));
    if (!*mods || (*mods)->get().is_null())
        return StringList{};
    return json_decode<StringList>((*mods)->get());
}

std::expected<BushVariant, StarException>
PlantDatabase::build_bush_variant(String const& bushName, float baseHueShift, String const& modName,
                                  float modHueShift) const {
    auto entry = bushConfigs_.find(bushName);
    if (entry == bushConfigs_.end())
        return std::unexpected(
            PlantDatabaseException::format("bush '{}' not found in plant database", bushName));
    auto const& config = entry->second;
    auto shapeArray = config.settings.get("shapes").and_then(&Json::array_ptr);
    if (!shapeArray)
        return std::unexpected(std::move(shapeArray.error()));
    List<BushVariant::BushShape> shapes;
    shapes.reserve((*shapeArray)->size());
    for (auto const& shape : **shapeArray) {
        auto fields = shape.object_ptr();
        if (!fields)
            return std::unexpected(std::move(fields.error()));
        auto base = (*fields)->get("base");
        if (!base)
            return std::unexpected(std::move(base.error()));
        auto image = base->get().as<String>();
        if (!image)
            return std::unexpected(std::move(image.error()));
        StringList mods;
        if (!modName.empty()) {
            auto modTable = (*fields)->get("mods");
            if (!modTable)
                return std::unexpected(std::move(modTable.error()));
            auto selection = modTable->get().find(modName);
            if (!selection)
                return std::unexpected(std::move(selection.error()));
            if (*selection) {
                auto parsed = json_decode<StringList>((*selection)->get());
                if (!parsed)
                    return std::unexpected(std::move(parsed.error()));
                mods = std::move(*parsed);
            }
        }
        shapes.push_back({std::move(*image), std::move(mods)});
    }
    auto ceiling = config.settings.get<bool>("ceiling", false);
    if (!ceiling)
        return std::unexpected(std::move(ceiling.error()));
    auto descriptions = resolve_descriptions(config.settings, bushName, std::cref(modName));
    if (!descriptions)
        return std::unexpected(std::move(descriptions.error()));
    auto ephemeral = config.settings.get<bool>("ephemeral", true);
    if (!ephemeral)
        return std::unexpected(std::move(ephemeral.error()));
    static Json const defaultDamageTable("/plants/bushDamage.config");
    auto damage = resolve_damage(*assets_, config.settings, defaultDamageTable);
    if (!damage)
        return std::unexpected(std::move(damage.error()));
    return BushVariant{
        .bushName = bushName,
        .modName = modName,
        .directory = config.directory,
        .shapes = std::move(shapes),
        .baseHueShift = baseHueShift,
        .modHueShift = modHueShift,
        .descriptions = std::move(*descriptions),
        .ceiling = *ceiling,
        .ephemeral = *ephemeral,
        .tileDamageParameters = std::move(*damage),
        .definition = modName.empty()
                          ? config.definition
                          : std::make_shared<PlantDefinition const>(PlantDefinition::Kind::Bush,
                                                                    config.definition->origin,
                                                                    bushName, modName),
    };
}

std::expected<std::shared_ptr<Plant>, StarException>
PlantDatabase::create_plant(TreeVariant const& variant, std::uint64_t seed) const {
    auto plant = Plant::create(root_, variant, seed);
    if (!plant)
        return std::unexpected(
            PlantDatabaseException(Star::format("Error constructing plant from tree variant stem: "
                                                "{} foliage: {}",
                                                variant.stemName, variant.foliageName),
                                   plant.error()));
    return plant;
}

std::expected<std::shared_ptr<Plant>, StarException>
PlantDatabase::create_plant(GrassVariant const& variant, std::uint64_t seed) const {
    auto plant = Plant::create(root_, variant, seed);
    if (!plant)
        return std::unexpected(PlantDatabaseException(Star::format("Error constructing plant from "
                                                                   "grass variant name: {}",
                                                                   variant.name),
                                                      plant.error()));
    return plant;
}

std::expected<std::shared_ptr<Plant>, StarException>
PlantDatabase::create_plant(BushVariant const& variant, std::uint64_t seed) const {
    auto plant = Plant::create(root_, variant, seed);
    if (!plant)
        return std::unexpected(
            PlantDatabaseException(Star::format("Error constructing plant from bush variant name: "
                                                "{} mod: {}",
                                                variant.bushName, variant.modName),
                                   plant.error()));
    return plant;
}

Json PlantDatabase::Config::to_json() const {
    return JsonObject{{"config", settings}, {"path", directory}};
}

std::expected<Json, StarException>
PlantDatabase::tree_foliage_config(String const& foliageName) const {
    auto config = treeFoliageConfigs_.get(foliageName);
    if (!config)
        return std::unexpected(std::move(config.error()));
    return config->get().to_json();
}

std::expected<Json, StarException> PlantDatabase::tree_stem_config(String const& stemName) const {
    auto config = treeStemConfigs_.get(stemName);
    if (!config)
        return std::unexpected(std::move(config.error()));
    return config->get().to_json();
}

}  // namespace Star
