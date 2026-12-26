import std;
import star.assets;
import star.bi_map;
import star.damage_database;
import star.damage_types;
import star.format;
import star.json;
import star.map;
import star.performance;
import star.string;

namespace Star {

namespace {

constexpr std::string_view DEFAULT_NAME = "default";

Json const& empty_effect_payload() {
    static Json const empty = JsonArray{};
    return empty;
}

}  // namespace

std::expected<std::shared_ptr<DamageDatabase>, StarException>
DamageDatabase::create(Assets const& assets) {
    performance::Span timing(performance::Metric::DamageCatalog);
    auto database = std::make_shared<DamageDatabase>(ConstructionKey{});
    String const elementalPath = "/damage/elementaltypes.config";
    auto elements = database->load_elemental_types_(assets, elementalPath);
    if (!elements)
        return std::unexpected(assets.with_asset_context(std::move(elements.error()), elementalPath,
                                                         "Loading elemental types"));

    auto files = assets.scan_extension("damage");
    if (!files)
        return std::unexpected(std::move(files.error()));
    auto queued = assets.queue_jsons(files->get());
    if (!queued)
        return std::unexpected(std::move(queued.error()));

    database->damageKinds_.reserve(files->get().size());
    for (auto const& file : files->get()) {
        auto const& path = file.string();
        auto loaded = database->register_damage_kind_(assets, path);
        if (!loaded)
            return std::unexpected(
                assets.with_asset_context(std::move(loaded.error()), path, "Loading damage kind"));
    }
    return database;
}

std::expected<void, StarException> DamageDatabase::load_elemental_types_(Assets const& assets,
                                                                         String const& path) {
    auto config = assets.json(path);
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto entries = config->object_ref();
    if (!entries)
        return std::unexpected(std::move(entries.error()));

    elementalTypes_.reserve(entries->get().size());
    for (auto const& [name, element] : entries->get()) {
        auto resistance = element.get<String>("resistanceStat");
        if (!resistance)
            return std::unexpected(std::move(resistance.error()));
        auto particleConfig = element.get("damageNumberParticles");
        if (!particleConfig)
            return std::unexpected(std::move(particleConfig.error()));
        auto particles = particleConfig->object_ref();
        if (!particles)
            return std::unexpected(std::move(particles.error()));

        HashMap<HitType, String> damageNumberParticles;
        damageNumberParticles.reserve(particles->get().size());
        for (auto const& [hitName, particle] : particles->get()) {
            auto hitType = enum_value<HIT_TYPE_NAMES>(hitName);
            if (!hitType)
                return std::unexpected(std::move(hitType.error()));
            auto particleName = particle.as<String>();
            if (!particleName)
                return std::unexpected(std::move(particleName.error()));
            damageNumberParticles.set(*hitType, std::move(*particleName));
        }
        elementalTypes_.insert(name, ElementalType{name, std::move(*resistance),
                                                   std::move(damageNumberParticles)});
    }
    return {};
}

std::expected<void, StarException> DamageDatabase::register_damage_kind_(Assets const& assets,
                                                                         String const& path) {
    auto config = assets.json(path);
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto key = config->get<String>("kind").and_then(CaseInsensitiveString::create);
    if (!key)
        return std::unexpected(std::move(key.error()));
    auto const& name = key->string();
    if (damageKinds_.contains(*key))
        return std::unexpected(StarException(
            Star::format("Duplicate damage kind Name {}. configfile {}", name, path)));

    HashMap<TargetMaterial, HashMap<HitType, DamageEffect>> effects;
    auto effectConfig = config->find("effects");
    if (!effectConfig)
        return std::unexpected(std::move(effectConfig.error()));
    if (*effectConfig && !(*effectConfig)->get().is_null()) {
        auto effectEntries = (*effectConfig)->get().object_ref();
        if (!effectEntries)
            return std::unexpected(std::move(effectEntries.error()));
        effects.reserve(effectEntries->get().size());
        for (auto const& [material, materialConfig] : effectEntries->get()) {
            auto hits = materialConfig.object_ref();
            if (!hits)
                return std::unexpected(std::move(hits.error()));
            HashMap<HitType, DamageEffect> materialEffects;
            materialEffects.reserve(hits->get().size());
            for (auto const& [hitName, hitConfig] : hits->get()) {
                auto sounds = hitConfig.find("sounds");
                if (!sounds)
                    return std::unexpected(std::move(sounds.error()));
                auto particles = hitConfig.find("particles");
                if (!particles)
                    return std::unexpected(std::move(particles.error()));
                auto hitType = enum_value<HIT_TYPE_NAMES>(hitName);
                if (!hitType)
                    return std::unexpected(std::move(hitType.error()));
                materialEffects.set(*hitType, DamageEffect{*sounds ? (*sounds)->get()
                                                                   : empty_effect_payload(),
                                                           *particles ? (*particles)->get()
                                                                      : empty_effect_payload()});
            }
            effects.insert(material, std::move(materialEffects));
        }
    }

    auto elementConfig = config->find("elementalType");
    if (!elementConfig)
        return std::unexpected(std::move(elementConfig.error()));
    auto elementName = DEFAULT_NAME;
    if (*elementConfig && !(*elementConfig)->get().is_null()) {
        auto configuredName = (*elementConfig)->get().string_ref();
        if (!configuredName)
            return std::unexpected(std::move(configuredName.error()));
        elementName = configuredName->get().utf8();
    }
    auto element = std::as_const(elementalTypes_).find_ref(elementName);
    if (!element)
        return std::unexpected(StarException(
            Star::format("Undefined elemental type {} in damage kind {}", elementName, name)));

    DamageKind kind{name, std::move(effects), *element};
    damageKinds_.insert(std::move(*key), std::move(kind));
    return {};
}

std::expected<std::reference_wrapper<DamageKind const>, StarException>
DamageDatabase::damage_kind(String const& kind) const& {
    auto name = kind.empty() ? DEFAULT_NAME : std::string_view(kind.utf8());
    auto key = CaseInsensitiveStringView::create(name);
    if (!key)
        return std::unexpected(std::move(key.error()));
    if (auto found = damageKinds_.find_ref(*key))
        return *found;
    return std::unexpected(
        StarException(Star::format("Unknown damage definition with kind '{}'.", name)));
}

std::expected<std::reference_wrapper<ElementalType const>, StarException>
DamageDatabase::elemental_type(String const& name) const& {
    if (auto found = elementalTypes_.find_ref(name))
        return *found;
    return std::unexpected(
        StarException(Star::format("Unknown elemental type with name '{}'.", name)));
}

}  // namespace Star
