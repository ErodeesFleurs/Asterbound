import std;
import star.assets;
import star.bi_map;
import star.damage_database;
import star.damage_types;
import star.format;
import star.json;
import star.map;
import star.string;

namespace Star {

namespace {

constexpr std::string_view default_name = "default";

Json const& empty_effect_payload() {
    static Json const empty = JsonArray{};
    return empty;
}

}  // namespace

std::expected<std::shared_ptr<DamageDatabase>, StarException>
DamageDatabase::create(Assets const& assets) {
    auto database = std::make_shared<DamageDatabase>(ConstructionKey{});
    String const elemental_path = "/damage/elementaltypes.config";
    auto elements = database->load_elemental_types(assets, elemental_path);
    if (!elements)
        return std::unexpected(assets.with_asset_context(std::move(elements.error()),
                                                         elemental_path,
                                                         "Loading elemental types"));

    auto files = assets.scan_extension("damage");
    if (!files)
        return std::unexpected(std::move(files.error()));
    auto queued = assets.queue_jsons(files->get());
    if (!queued)
        return std::unexpected(std::move(queued.error()));

    database->m_damage_kinds.reserve(files->get().size());
    for (auto const& file : files->get()) {
        auto const& path = file.string();
        auto loaded = database->register_damage_kind(assets, path);
        if (!loaded)
            return std::unexpected(
                assets.with_asset_context(std::move(loaded.error()), path, "Loading damage kind"));
    }
    return database;
}

std::expected<void, StarException> DamageDatabase::load_elemental_types(Assets const& assets,
                                                                        String const& path) {
    auto config = assets.json(path);
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto entries = config->object_ref();
    if (!entries)
        return std::unexpected(std::move(entries.error()));

    m_elemental_types.reserve(entries->get().size());
    for (auto const& [name, element] : entries->get()) {
        auto resistance = element.get_string("resistanceStat");
        if (!resistance)
            return std::unexpected(std::move(resistance.error()));
        auto particle_config = element.get("damageNumberParticles");
        if (!particle_config)
            return std::unexpected(std::move(particle_config.error()));
        auto particles = particle_config->object_ref();
        if (!particles)
            return std::unexpected(std::move(particles.error()));

        HashMap<HitType, String> damage_number_particles;
        damage_number_particles.reserve(particles->get().size());
        for (auto const& [hit_name, particle] : particles->get()) {
            auto hit_type = enum_value<HitTypeNames>(hit_name);
            if (!hit_type)
                return std::unexpected(std::move(hit_type.error()));
            auto particle_name = particle.to_string();
            if (!particle_name)
                return std::unexpected(std::move(particle_name.error()));
            damage_number_particles.set(*hit_type, std::move(*particle_name));
        }
        m_elemental_types.insert(name, ElementalType{name, std::move(*resistance),
                                                     std::move(damage_number_particles)});
    }
    return {};
}

std::expected<void, StarException> DamageDatabase::register_damage_kind(Assets const& assets,
                                                                        String const& path) {
    auto config = assets.json(path);
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto key = config->get_string("kind").and_then(CaseInsensitiveString::create);
    if (!key)
        return std::unexpected(std::move(key.error()));
    auto const& name = key->string();
    if (m_damage_kinds.contains(*key))
        return std::unexpected(StarException(
            Star::format("Duplicate damage kind Name {}. configfile {}", name, path)));

    HashMap<TargetMaterial, HashMap<HitType, DamageEffect>> effects;
    auto effect_config = config->find("effects");
    if (!effect_config)
        return std::unexpected(std::move(effect_config.error()));
    if (*effect_config && !(*effect_config)->get().is_null()) {
        auto effect_entries = (*effect_config)->get().object_ref();
        if (!effect_entries)
            return std::unexpected(std::move(effect_entries.error()));
        effects.reserve(effect_entries->get().size());
        for (auto const& [material, material_config] : effect_entries->get()) {
            auto hits = material_config.object_ref();
            if (!hits)
                return std::unexpected(std::move(hits.error()));
            HashMap<HitType, DamageEffect> material_effects;
            material_effects.reserve(hits->get().size());
            for (auto const& [hit_name, hit_config] : hits->get()) {
                auto sounds = hit_config.find("sounds");
                if (!sounds)
                    return std::unexpected(std::move(sounds.error()));
                auto particles = hit_config.find("particles");
                if (!particles)
                    return std::unexpected(std::move(particles.error()));
                auto hit_type = enum_value<HitTypeNames>(hit_name);
                if (!hit_type)
                    return std::unexpected(std::move(hit_type.error()));
                material_effects.set(*hit_type, DamageEffect{*sounds ? (*sounds)->get()
                                                                     : empty_effect_payload(),
                                                             *particles ? (*particles)->get()
                                                                        : empty_effect_payload()});
            }
            effects.insert(material, std::move(material_effects));
        }
    }

    auto element_config = config->find("elementalType");
    if (!element_config)
        return std::unexpected(std::move(element_config.error()));
    auto element_name = default_name;
    if (*element_config && !(*element_config)->get().is_null()) {
        auto configured_name = (*element_config)->get().string_ref();
        if (!configured_name)
            return std::unexpected(std::move(configured_name.error()));
        element_name = configured_name->get().utf8();
    }
    auto element = std::as_const(m_elemental_types).find_ref(element_name);
    if (!element)
        return std::unexpected(StarException(
            Star::format("Undefined elemental type {} in damage kind {}", element_name, name)));

    DamageKind kind{name, std::move(effects), *element};
    m_damage_kinds.insert(std::move(*key), std::move(kind));
    return {};
}

std::expected<std::reference_wrapper<DamageKind const>, StarException>
DamageDatabase::damage_kind(String const& kind) const& {
    auto name = kind.empty() ? default_name : std::string_view(kind.utf8());
    auto key = CaseInsensitiveStringView::create(name);
    if (!key)
        return std::unexpected(std::move(key.error()));
    if (auto found = m_damage_kinds.find_ref(*key))
        return *found;
    return std::unexpected(
        StarException(Star::format("Unknown damage definition with kind '{}'.", name)));
}

std::expected<std::reference_wrapper<ElementalType const>, StarException>
DamageDatabase::elemental_type(String const& name) const& {
    if (auto found = m_elemental_types.find_ref(name))
        return *found;
    return std::unexpected(
        StarException(Star::format("Unknown elemental type with name '{}'.", name)));
}

}  // namespace Star
