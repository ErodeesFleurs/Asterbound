import std;
import star.asset_path;
import star.assets;
import star.bi_map;
import star.collision_block;
import star.color;
import star.format;
import star.game_types;
import star.image_metadata_database;
import star.item_descriptor;
import star.json;
import star.json_codec;
import star.json_extra;
import star.liquid_types;
import star.list;
import star.logging;
import star.map;
import star.material_database;
import star.material_render_profile;
import star.material_types;
import star.math_common;
import star.particle_database;
import star.random;
import star.string;
import star.tile_damage;

namespace Star {

namespace {

constexpr char META_MATERIAL_PATH[] = "/metamaterials.config";

template <std::unsigned_integral Value>
std::expected<Value, StarException> checked_unsigned(std::int64_t value, std::string_view key) {
    if (!std::in_range<Value>(value))
        return std::unexpected(MaterialException::format("{} value {} is out of range [0, {}]", key,
                                                         value, std::numeric_limits<Value>::max()));
    return static_cast<Value>(value);
}

template <std::unsigned_integral Value>
std::expected<Value, StarException>
checked_unsigned(std::expected<std::int64_t, StarException> value, std::string_view key) {
    if (!value)
        return std::unexpected(std::move(value.error()));
    return checked_unsigned<Value>(*value, key);
}

std::expected<float, StarException> read_consume_liquid(Json const& entry) {
    auto amount = entry.get<double>("consumeLiquid", 0.0);
    if (!amount)
        return std::unexpected(std::move(amount.error()));
    if (!is_finite(*amount) || *amount < 0.0 || *amount > std::numeric_limits<float>::max())
        return std::unexpected(
            MaterialException("consumeLiquid must be a finite, nonnegative float"));
    return static_cast<float>(*amount);
}

template <typename Interaction>
concept catalog_liquid_interaction = std::same_as<Interaction, LiquidMaterialInteraction> ||
                                     std::same_as<Interaction, LiquidModInteraction>;

template <std::unsigned_integral Id, catalog_liquid_interaction Interaction>
std::expected<void, StarException>
load_liquid_interactions(Json const& config, Id id, String const& transformKey, Id transformDefault,
                         HashMap<std::pair<LiquidId, Id>, Interaction>& interactions) {
    auto node = config.find("liquidInteractions");
    if (!node)
        return std::unexpected(std::move(node.error()));
    if (!*node || (*node)->get().is_null())
        return {};
    auto entries = (*node)->get().iterate_array();
    if (!entries)
        return std::unexpected(std::move(entries.error()));
    for (auto const& entry : *entries) {
        auto liquid = checked_unsigned<LiquidId>(entry.get<std::int64_t>("liquidId"), "liquidId");
        if (!liquid)
            return std::unexpected(std::move(liquid.error()));
        auto consume = read_consume_liquid(entry);
        if (!consume)
            return std::unexpected(std::move(consume.error()));
        auto transform =
            checked_unsigned<Id>(entry.get<std::int64_t>(transformKey, transformDefault),
                                 transformKey.utf8());
        if (!transform)
            return std::unexpected(std::move(transform.error()));
        auto topOnly = entry.get<bool>("topOnly", false);
        if (!topOnly)
            return std::unexpected(std::move(topOnly.error()));

        // Forward references and sentinels are valid. The last entry for a liquid wins.
        interactions.insert_or_assign({*liquid, id}, Interaction{*consume, *transform, *topOnly});
    }
    return {};
}

String meta_declaration(std::size_t sourceEntry) {
    if (sourceEntry == 0)
        return "the engine";
    return Star::format("'{}' entry #{}", META_MATERIAL_PATH, sourceEntry);
}

TileDamageParameters const& default_damage_parameters() {
    static TileDamageParameters const parameters;
    return parameters;
}

}  // namespace

std::expected<void, StarException> MaterialDatabase::AssetInfo::load_descriptions() {
    auto drop = asset.config.get<String>("itemDrop", "");
    if (!drop)
        return std::unexpected(std::move(drop.error()));
    itemDrop = std::move(*drop);
    auto text = asset.config.get<String>("description", "");
    if (!text)
        return std::unexpected(std::move(text.error()));
    description = std::move(*text);
    auto shortText = asset.config.get<String>("shortdescription", "");
    if (!shortText)
        return std::unexpected(std::move(shortText.error()));
    shortDescription = std::move(*shortText);
    return {};
}

std::expected<String, StarException>
MaterialDatabase::AssetInfo::description_for(String const& species) const {
    auto text = asset.config.opt<String>(Star::format("{}Description", species));
    if (!text)
        return std::unexpected(std::move(text.error()));
    if (*text)
        return std::move(**text);
    return description;
}

std::expected<Color, StarException>
MaterialDatabase::AssetInfo::load_media(ParticleDatabase const& particles) {
    auto colorConfig = asset.config.get("particleColor", JsonArray{0, 0, 0, 255});
    if (!colorConfig)
        return std::unexpected(std::move(colorConfig.error()));
    auto color = colorConfig->as<Color>();
    if (!color)
        return std::unexpected(std::move(color.error()));

    auto particle = asset.config.opt<String>("miningParticle");
    if (!particle)
        return std::unexpected(std::move(particle.error()));
    if (*particle) {
        auto value = particles.config(**particle);
        if (!value)
            return std::unexpected(std::move(value.error()));
        miningParticle = std::move(*value);
    }

    auto sounds = asset.config.find("miningSounds");
    if (!sounds)
        return std::unexpected(std::move(sounds.error()));
    if (*sounds && !(*sounds)->get().is_null()) {
        auto names = json_decode<StringList>((*sounds)->get());
        if (!names)
            return std::unexpected(std::move(names.error()));
        for (auto& name : *names)
            name = AssetPath::relative_to(asset.path, name);
        miningSounds = std::move(*names);
    }

    auto footstep = asset.config.opt<String>("footstepSound");
    if (!footstep)
        return std::unexpected(std::move(footstep.error()));
    if (*footstep)
        footstepSound = AssetPath::relative_to(asset.path, **footstep);
    return *color;
}

std::expected<void, StarException> MaterialDatabase::AssetInfo::load_render_and_damage(
    Assets const& assets, ImageMetadataDatabase const& imageMetadata, String const& templateBase,
    String const& harvestKey) {
    auto renderConfig = asset.config.find("renderTemplate");
    if (!renderConfig)
        return std::unexpected(std::move(renderConfig.error()));
    if (*renderConfig && !(*renderConfig)->get().is_null()) {
        auto renderTemplate = assets.fetch_json((*renderConfig)->get(), templateBase);
        if (!renderTemplate)
            return std::unexpected(std::move(renderTemplate.error()));
        auto parameters = asset.config.get("renderParameters");
        if (!parameters)
            return std::unexpected(std::move(parameters.error()));
        auto profile =
            parse_material_render_profile(imageMetadata, json_merge(*renderTemplate, *parameters),
                                          asset.path);
        if (!profile)
            return std::unexpected(std::move(profile.error()));
        renderProfile.emplace(std::move(*profile));
    }

    auto damageConfig = asset.config.get("damageTable", "/tiles/defaultDamage.config");
    if (!damageConfig)
        return std::unexpected(std::move(damageConfig.error()));
    auto damage = assets.fetch_json(*damageConfig);
    if (!damage)
        return std::unexpected(std::move(damage.error()));
    auto health = asset.config.opt<float>("health");
    if (!health)
        return std::unexpected(std::move(health.error()));
    auto harvest = asset.config.opt<std::int64_t>(harvestKey);
    if (!harvest)
        return std::unexpected(std::move(harvest.error()));
    std::optional<unsigned> harvestLevel;
    if (*harvest) {
        auto level = checked_unsigned<unsigned>(**harvest, harvestKey.utf8());
        if (!level)
            return std::unexpected(std::move(level.error()));
        harvestLevel = *level;
    }
    auto value = TileDamageParameters::create(assets, *damage, *health, harvestLevel);
    if (!value)
        return std::unexpected(std::move(value.error()));
    damageParameters = std::move(*value);
    return {};
}

std::expected<std::shared_ptr<MaterialDatabase>, StarException>
MaterialDatabase::create(Assets const& assets, ParticleDatabase const& particles,
                         ImageMetadataDatabase const& imageMetadata, Logger& logger,
                         RandomService& random) {
    auto result = std::make_shared<MaterialDatabase>(ConstructionKey{}, random);
    auto loaded = result->load_(assets, particles, imageMetadata, logger);
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    return result;
}

std::expected<void, StarException> MaterialDatabase::load_meta_materials_(Assets const& assets,
                                                                          Logger& logger) {
    set_meta_material_(EMPTY_MATERIAL_ID, {"metamaterial:empty", CollisionKind::None, false});
    set_meta_material_(NULL_MATERIAL_ID, {"metamaterial:null", CollisionKind::Block, true});
    set_meta_material_(STRUCTURE_MATERIAL_ID,
                       {"metamaterial:structure", CollisionKind::Block, true});
    set_meta_material_(BIOME_MATERIAL_ID, {"metamaterial:biome", CollisionKind::Block, true});
    set_meta_material_(BIOME1_MATERIAL_ID, {"metamaterial:biome1", CollisionKind::Block, true});
    set_meta_material_(BIOME2_MATERIAL_ID, {"metamaterial:biome2", CollisionKind::Block, true});
    set_meta_material_(BIOME3_MATERIAL_ID, {"metamaterial:biome3", CollisionKind::Block, true});
    set_meta_material_(BIOME4_MATERIAL_ID, {"metamaterial:biome4", CollisionKind::Block, true});
    set_meta_material_(BIOME5_MATERIAL_ID, {"metamaterial:biome5", CollisionKind::Block, true});
    set_meta_material_(BOUNDARY_MATERIAL_ID,
                       {"metamaterial:boundary", CollisionKind::Slippery, true});
    set_meta_material_(OBJECT_SOLID_MATERIAL_ID,
                       {"metamaterial:objectsolid", CollisionKind::Block, true});
    set_meta_material_(OBJECT_PLATFORM_MATERIAL_ID,
                       {"metamaterial:objectplatform", CollisionKind::Platform, false});

    auto metaConfig = assets.json(META_MATERIAL_PATH);
    if (!metaConfig)
        return std::unexpected(std::move(metaConfig.error()));
    auto metas = metaConfig->iterate_array();
    if (!metas)
        return std::unexpected(std::move(metas.error()));
    std::size_t sourceEntry = 0;
    for (auto const& meta : *metas) {
        ++sourceEntry;
        auto name = meta.get<String>("name");
        if (!name)
            return std::unexpected(std::move(name.error()));
        auto materialName = "metamaterial:" + *name;
        if (auto previous = metaMaterialIndex_.maybe(materialName)) {
            auto const& original = *metaMaterials_[meta_material_slot_(*previous)];
            auto logged = logger.info("Metamaterial '{}' in {} has duplicate material name, first "
                                      "declared in {}",
                                      materialName, meta_declaration(sourceEntry),
                                      meta_declaration(original.sourceEntry));
            if (!logged)
                return std::unexpected(std::move(logged.error()));
            continue;
        }
        auto rawId = meta.get<double>("materialId");
        if (!rawId)
            return std::unexpected(std::move(rawId.error()));
        if (!is_finite(*rawId) || *rawId < FIRST_META_MATERIAL_ID ||
            *rawId >= FIRST_ENGINE_META_MATERIAL_ID) {
            auto logged = logger.info("Material id {} for metamaterial '{}' in {} does not fall "
                                      "within the valid range!",
                                      *rawId, materialName, meta_declaration(sourceEntry));
            if (!logged)
                return std::unexpected(std::move(logged.error()));
            continue;
        }
        auto id = static_cast<MaterialId>(*rawId);
        if (contains_meta_material_(id)) {
            auto const& original = *metaMaterials_[meta_material_slot_(id)];
            auto logged = logger.info("Material id {} for metamaterial '{}' in {} conflicts with "
                                      "'{}' first declared in {}",
                                      id, materialName, meta_declaration(sourceEntry),
                                      original.name, meta_declaration(original.sourceEntry));
            if (!logged)
                return std::unexpected(std::move(logged.error()));
            continue;
        }
        auto collisionName = meta.get<String>("collisionKind");
        if (!collisionName)
            return std::unexpected(std::move(collisionName.error()));
        auto collision = enum_value<COLLISION_KIND_NAMES>(*collisionName);
        if (!collision)
            return std::unexpected(std::move(collision.error()));
        auto blocks = meta.get<bool>("blocksLiquidFlow", is_solid_colliding(*collision));
        if (!blocks)
            return std::unexpected(std::move(blocks.error()));
        set_meta_material_(id, {std::move(materialName), *collision, *blocks, sourceEntry});
    }
    return {};
}

std::expected<void, StarException>
MaterialDatabase::load_(Assets const& assets, ParticleDatabase const& particles,
                        ImageMetadataDatabase const& imageMetadata, Logger& logger) {
    auto metaMods =
        BiMap<String, ModId>::create({{"metamod:none", NO_MOD_ID},
                                      {"metamod:biome", BIOME_MOD_ID},
                                      {"metamod:undergroundbiome", UNDERGROUND_BIOME_MOD_ID}});
    if (!metaMods)
        return std::unexpected(std::move(metaMods.error()));
    metaModIndex_ = std::move(*metaMods);
    auto metaMaterials = load_meta_materials_(assets, logger);
    if (!metaMaterials)
        return std::unexpected(assets.with_asset_context(std::move(metaMaterials.error()),
                                                         META_MATERIAL_PATH,
                                                         "Loading metamaterials"));

    auto materials = assets.scan_extension("material");
    if (!materials)
        return std::unexpected(std::move(materials.error()));
    auto mods = assets.scan_extension("matmod");
    if (!mods)
        return std::unexpected(std::move(mods.error()));
    auto queuedMaterials = assets.queue_jsons(materials->get());
    if (!queuedMaterials)
        return std::unexpected(std::move(queuedMaterials.error()));
    auto queuedMods = assets.queue_jsons(mods->get());
    if (!queuedMods)
        return std::unexpected(std::move(queuedMods.error()));

    for (auto const& path : materials->get()) {
        auto const& file = path.string();
        auto readFile = [&]() -> std::expected<void, StarException> {
            auto node = assets.json(file);
            if (!node)
                return std::unexpected(std::move(node.error()));
            auto id =
                checked_unsigned<MaterialId>(node->get<std::int64_t>("materialId"), "materialId");
            if (!id)
                return std::unexpected(std::move(id.error()));
            auto name = node->get<String>("materialName");
            if (!name)
                return std::unexpected(std::move(name.error()));

            auto material = std::make_unique<MaterialInfo>();
            material->name = std::move(*name);
            material->asset = {file, std::move(*node)};
            auto const& config = material->asset.config;

            auto descriptions = material->load_descriptions();
            if (!descriptions)
                return std::unexpected(std::move(descriptions.error()));
            auto category = config.get<String>("category");
            if (!category)
                return std::unexpected(std::move(category.error()));
            material->category = std::move(*category);
            auto color = material->load_media(particles);
            if (!color)
                return std::unexpected(std::move(color.error()));
            material->particleColor = *color;

            auto tillableMod =
                checked_unsigned<ModId>(config.get<std::int64_t>("tillableMod", NO_MOD_ID),
                                        "tillableMod");
            if (!tillableMod)
                return std::unexpected(std::move(tillableMod.error()));
            material->tillableMod = *tillableMod;
            auto soil = config.get<bool>("soil", false);
            if (!soil)
                return std::unexpected(std::move(soil.error()));
            material->soil = *soil;
            auto falling = config.get<bool>("falling", false);
            if (!falling)
                return std::unexpected(std::move(falling.error()));
            auto cascading = config.get<bool>("cascading", false);
            if (!cascading)
                return std::unexpected(std::move(cascading.error()));
            if (*cascading)
                material->fallingBehavior = FallingBehavior::Cascading;
            else if (*falling)
                material->fallingBehavior = FallingBehavior::Falling;

            // Materials resolve the render template relative to the declaring file.
            auto renderAndDamage = material->load_render_and_damage(assets, imageMetadata, file,
                                                                    "requiredHarvestLevel");
            if (!renderAndDamage)
                return std::unexpected(std::move(renderAndDamage.error()));
            auto collisionName = config.get<String>("collisionKind", "block");
            if (!collisionName)
                return std::unexpected(std::move(collisionName.error()));
            auto collision = enum_value<COLLISION_KIND_NAMES>(*collisionName);
            if (!collision)
                return std::unexpected(std::move(collision.error()));
            material->collisionKind = *collision;
            auto foregroundOnly = config.get<bool>("foregroundOnly", false);
            if (!foregroundOnly)
                return std::unexpected(std::move(foregroundOnly.error()));
            material->foregroundOnly = *foregroundOnly;
            auto supportsMods =
                config.get<bool>("supportsMods",
                                 material->fallingBehavior == FallingBehavior::Stationary &&
                                     *collision == CollisionKind::Block);
            if (!supportsMods)
                return std::unexpected(std::move(supportsMods.error()));
            material->supportsMods = *supportsMods;
            auto blocks = config.get<bool>("blocksLiquidFlow", is_solid_colliding(*collision));
            if (!blocks)
                return std::unexpected(std::move(blocks.error()));
            material->blocksLiquidFlow = *blocks;

            auto registered = register_material_(assets, *id, std::move(material));
            if (!registered)
                return std::unexpected(std::move(registered.error()));
            return load_liquid_interactions(config, *id, "transformMaterialId", NULL_MATERIAL_ID,
                                            liquidMaterialInteractions_);
        };
        auto loaded = readFile();
        if (!loaded)
            return std::unexpected(
                assets.with_asset_context(MaterialException(Star::format("Error loading material "
                                                                         "file {}",
                                                                         file),
                                                            loaded.error()),
                                          file, "Loading material"));
    }

    for (auto const& path : mods->get()) {
        auto const& file = path.string();
        auto readFile = [&]() -> std::expected<void, StarException> {
            auto node = assets.json(file);
            if (!node)
                return std::unexpected(std::move(node.error()));
            auto id = checked_unsigned<ModId>(node->get<std::int64_t>("modId"), "modId");
            if (!id)
                return std::unexpected(std::move(id.error()));
            auto name = node->get<String>("modName");
            if (!name)
                return std::unexpected(std::move(name.error()));

            auto mod = std::make_unique<ModInfo>();
            mod->name = std::move(*name);
            mod->asset = {file, std::move(*node)};
            auto const& config = mod->asset.config;

            auto descriptions = mod->load_descriptions();
            if (!descriptions)
                return std::unexpected(std::move(descriptions.error()));
            auto color = mod->load_media(particles);
            if (!color)
                return std::unexpected(std::move(color.error()));
            auto tilled = config.get<bool>("tilled", false);
            if (!tilled)
                return std::unexpected(std::move(tilled.error()));
            mod->tilled = *tilled;
            auto breaksWithTile = config.get<bool>("breaksWithTile", false);
            if (!breaksWithTile)
                return std::unexpected(std::move(breaksWithTile.error()));
            mod->breaksWithTile = *breaksWithTile;

            // Matmods resolve the render template from the asset root, not the declaring file.
            auto renderAndDamage =
                mod->load_render_and_damage(assets, imageMetadata, "/", "harvestLevel");
            if (!renderAndDamage)
                return std::unexpected(std::move(renderAndDamage.error()));
            auto registered = register_mod_(assets, *id, std::move(mod));
            if (!registered)
                return std::unexpected(std::move(registered.error()));
            return load_liquid_interactions(config, *id, "transformModId", NO_MOD_ID,
                                            liquidModInteractions_);
        };
        auto loaded = readFile();
        if (!loaded)
            return std::unexpected(
                assets
                    .with_asset_context(MaterialException(Star::format("Error loading mod file {}",
                                                                       file),
                                                          loaded.error()),
                                        file, "Loading material mod"));
    }

    String const footstepPath = "/client.config:defaultFootstepSound";
    auto footstepConfig = assets.json(footstepPath);
    if (!footstepConfig)
        return std::unexpected(assets.with_asset_context(std::move(footstepConfig.error()),
                                                         footstepPath,
                                                         "Loading default footstep sound"));
    auto footstep = footstepConfig->as<String>();
    if (!footstep)
        return std::unexpected(assets.with_asset_context(std::move(footstep.error()), footstepPath,
                                                         "Loading default footstep sound"));
    defaultFootstepSound_ = std::move(*footstep);
    return {};
}

StringList MaterialDatabase::material_names() const {
    StringList names;
    names.reserve(materialIndex_.size() + metaMaterialIndex_.size());
    for (auto const& [name, id] : materialIndex_)
        names.push_back(name);
    for (auto const& [name, id] : metaMaterialIndex_)
        names.push_back(name);
    return names;
}

bool MaterialDatabase::is_meta_material_name(String const& name) const {
    return metaMaterialIndex_.contains(name);
}

bool MaterialDatabase::is_material_name(String const& name) const {
    return materialIndex_.contains(name) || metaMaterialIndex_.contains(name);
}

bool MaterialDatabase::is_valid_material_id(MaterialId id) const {
    return is_real_material(id) ? contains_material_(id) : contains_meta_material_(id);
}

std::expected<MaterialId, StarException> MaterialDatabase::material_id(String const& name) const {
    if (auto id = metaMaterialIndex_.maybe(name))
        return *id;
    auto id = materialIndex_.get(name);
    if (!id)
        return std::unexpected(std::move(id.error()));
    return id->get();
}

std::expected<String, StarException> MaterialDatabase::material_name(MaterialId id) const {
    if (is_real_material(id)) {
        auto info = get_material_info_(id);
        if (!info)
            return std::unexpected(std::move(info.error()));
        return info->get().name;
    }
    auto info = get_meta_material_info_(id);
    if (!info)
        return std::unexpected(std::move(info.error()));
    return info->get().name;
}

std::expected<std::optional<std::reference_wrapper<MaterialAsset const>>, StarException>
MaterialDatabase::material_asset(MaterialId id) const {
    if (!is_real_material(id))
        return std::nullopt;
    auto info = get_material_info_(id);
    if (!info)
        return std::unexpected(std::move(info.error()));
    return std::cref(info->get().asset);
}

std::expected<String, StarException>
MaterialDatabase::material_description(MaterialId id, String const& species) const {
    auto info = get_material_info_(id);
    if (!info)
        return std::unexpected(std::move(info.error()));
    return info->get().description_for(species);
}

std::expected<String, StarException> MaterialDatabase::material_description(MaterialId id) const {
    auto info = get_material_info_(id);
    if (!info)
        return std::unexpected(std::move(info.error()));
    return info->get().description;
}

std::expected<String, StarException>
MaterialDatabase::material_short_description(MaterialId id) const {
    auto info = get_material_info_(id);
    if (!info)
        return std::unexpected(std::move(info.error()));
    return info->get().shortDescription;
}

std::expected<String, StarException> MaterialDatabase::material_category(MaterialId id) const {
    auto info = get_material_info_(id);
    if (!info)
        return std::unexpected(std::move(info.error()));
    return info->get().category;
}

StringList MaterialDatabase::mod_names() const {
    StringList names;
    names.reserve(modIndex_.size() + metaModIndex_.size());
    for (auto const& [name, id] : modIndex_)
        names.push_back(name);
    for (auto [name, id] : metaModIndex_)
        names.push_back(name);
    return names;
}

bool MaterialDatabase::is_mod_name(String const& name) const {
    return modIndex_.contains(name) || metaModIndex_.contains_left(name);
}

bool MaterialDatabase::is_valid_mod_id(ModId id) const {
    return is_real_mod(id) ? contains_mod_(id) : metaModIndex_.contains_right(id);
}

std::expected<ModId, StarException> MaterialDatabase::mod_id(String const& name) const {
    if (auto id = metaModIndex_.maybe_right(name))
        return *id;
    auto id = modIndex_.get(name);
    if (!id)
        return std::unexpected(std::move(id.error()));
    return id->get();
}

std::expected<std::reference_wrapper<String const>, StarException>
MaterialDatabase::mod_name(ModId id) const {
    if (!is_real_mod(id))
        return metaModIndex_.get_left(id);
    auto info = get_mod_info_(id);
    if (!info)
        return std::unexpected(std::move(info.error()));
    return std::cref(info->get().name);
}

std::expected<std::optional<std::reference_wrapper<MaterialAsset const>>, StarException>
MaterialDatabase::mod_asset(ModId id) const {
    if (!is_real_mod(id))
        return std::nullopt;
    auto info = get_mod_info_(id);
    if (!info)
        return std::unexpected(std::move(info.error()));
    return std::cref(info->get().asset);
}

std::expected<String, StarException>
MaterialDatabase::mod_description(ModId id, String const& species) const {
    auto info = get_mod_info_(id);
    if (!info)
        return std::unexpected(std::move(info.error()));
    return info->get().description_for(species);
}

std::expected<String, StarException> MaterialDatabase::mod_description(ModId id) const {
    auto info = get_mod_info_(id);
    if (!info)
        return std::unexpected(std::move(info.error()));
    return info->get().description;
}

std::expected<String, StarException> MaterialDatabase::mod_short_description(ModId id) const {
    auto info = get_mod_info_(id);
    if (!info)
        return std::unexpected(std::move(info.error()));
    return info->get().shortDescription;
}

String MaterialDatabase::default_footstep_sound() const {
    return defaultFootstepSound_;
}

std::expected<std::reference_wrapper<TileDamageParameters const>, StarException>
MaterialDatabase::material_damage_parameters(MaterialId id) const {
    if (!is_real_material(id))
        return std::cref(default_damage_parameters());
    auto info = get_material_info_(id);
    if (!info)
        return std::unexpected(std::move(info.error()));
    return std::cref(info->get().damageParameters);
}

std::expected<std::reference_wrapper<TileDamageParameters const>, StarException>
MaterialDatabase::mod_damage_parameters(ModId id) const {
    if (!is_real_mod(id))
        return std::cref(default_damage_parameters());
    auto info = get_mod_info_(id);
    if (!info)
        return std::unexpected(std::move(info.error()));
    return std::cref(info->get().damageParameters);
}

std::expected<bool, StarException> MaterialDatabase::mod_breaks_with_tile(ModId id) const {
    if (!is_real_mod(id))
        return false;
    auto info = get_mod_info_(id);
    if (!info)
        return std::unexpected(std::move(info.error()));
    return info->get().breaksWithTile;
}

std::expected<CollisionKind, StarException>
MaterialDatabase::material_collision_kind(MaterialId id) const {
    if (is_real_material(id)) {
        auto info = get_material_info_(id);
        if (!info)
            return std::unexpected(std::move(info.error()));
        return info->get().collisionKind;
    }
    if (contains_meta_material_(id))
        return metaMaterials_[meta_material_slot_(id)]->collisionKind;
    return CollisionKind::Block;
}

std::expected<bool, StarException> MaterialDatabase::can_place_in_layer(MaterialId id,
                                                                        TileLayer layer) const {
    if (layer != TileLayer::Background)
        return true;
    auto info = get_material_info_(id);
    if (!info)
        return std::unexpected(std::move(info.error()));
    return !info->get().foregroundOnly;
}

std::expected<ItemDescriptor, StarException>
MaterialDatabase::material_item_drop(MaterialId id) const {
    if (is_real_material(id)) {
        auto info = get_material_info_(id);
        if (!info)
            return std::unexpected(std::move(info.error()));
        auto const& drop = info->get().itemDrop;
        if (!drop.empty())
            return ItemDescriptor::create(drop, 1, JsonObject());
    }
    return ItemDescriptor();
}

std::expected<ItemDescriptor, StarException> MaterialDatabase::mod_item_drop(ModId id) const {
    if (is_real_mod(id)) {
        auto info = get_mod_info_(id);
        if (!info)
            return std::unexpected(std::move(info.error()));
        auto const& drop = info->get().itemDrop;
        if (!drop.empty())
            return ItemDescriptor::create(drop, 1);
    }
    return ItemDescriptor();
}

std::expected<MaterialColorVariant, StarException>
MaterialDatabase::material_color_variants(MaterialId id) const {
    if (is_real_material(id)) {
        auto info = get_material_info_(id);
        if (!info)
            return std::unexpected(std::move(info.error()));
        if (auto const& profile = info->get().renderProfile)
            return profile->colorVariants;
    }
    return 0;
}

std::expected<MaterialColorVariant, StarException>
MaterialDatabase::mod_color_variants(ModId id) const {
    if (is_real_mod(id)) {
        auto info = get_mod_info_(id);
        if (!info)
            return std::unexpected(std::move(info.error()));
        if (auto const& profile = info->get().renderProfile)
            return profile->colorVariants;
    }
    return 0;
}

std::expected<bool, StarException> MaterialDatabase::is_multi_color(MaterialId id) const {
    auto variants = material_color_variants(id);
    if (!variants)
        return std::unexpected(std::move(variants.error()));
    return *variants > 0;
}

std::expected<std::shared_ptr<ParticleConfig>, StarException>
MaterialDatabase::mining_particle(MaterialId materialId, ModId modId) const {
    if (is_real_mod(modId)) {
        auto info = get_mod_info_(modId);
        if (!info)
            return std::unexpected(std::move(info.error()));
        if (auto const& particle = info->get().miningParticle)
            return particle;
    }
    if (is_real_material(materialId)) {
        auto info = get_material_info_(materialId);
        if (!info)
            return std::unexpected(std::move(info.error()));
        if (auto const& particle = info->get().miningParticle)
            return particle;
    }
    return std::shared_ptr<ParticleConfig>();
}

std::expected<String, StarException> MaterialDatabase::mining_sound(MaterialId materialId,
                                                                    ModId modId) const {
    if (is_real_mod(modId)) {
        auto info = get_mod_info_(modId);
        if (!info)
            return std::unexpected(std::move(info.error()));
        auto const& sounds = info->get().miningSounds;
        if (!sounds.empty())
            return random_.sample_value(sounds);
    }
    if (is_real_material(materialId)) {
        auto info = get_material_info_(materialId);
        if (!info)
            return std::unexpected(std::move(info.error()));
        auto const& sounds = info->get().miningSounds;
        if (!sounds.empty())
            return random_.sample_value(sounds);
    }
    return String();
}

std::expected<String, StarException> MaterialDatabase::footstep_sound(MaterialId materialId,
                                                                      ModId modId) const {
    if (is_real_mod(modId)) {
        auto info = get_mod_info_(modId);
        if (!info)
            return std::unexpected(std::move(info.error()));
        auto const& sound = info->get().footstepSound;
        if (!sound.empty())
            return sound;
    }
    if (is_real_material(materialId)) {
        auto info = get_material_info_(materialId);
        if (!info)
            return std::unexpected(std::move(info.error()));
        auto const& sound = info->get().footstepSound;
        if (!sound.empty())
            return sound;
    }
    return defaultFootstepSound_;
}

std::expected<Color, StarException>
MaterialDatabase::material_particle_color(MaterialId id, MaterialHue hueShift) const {
    auto info = get_material_info_(id);
    if (!info)
        return std::unexpected(std::move(info.error()));
    auto color = info->get().particleColor;
    color.set_hue(positive_mod(color.hue() + material_hue_to_degrees(hueShift) / 360.0f, 1.0f));
    return color;
}

std::expected<bool, StarException> MaterialDatabase::is_tilled_mod(ModId id) const {
    if (!is_real_mod(id))
        return false;
    auto info = get_mod_info_(id);
    if (!info)
        return std::unexpected(std::move(info.error()));
    return info->get().tilled;
}

std::expected<bool, StarException> MaterialDatabase::is_soil(MaterialId id) const {
    if (!is_real_material(id))
        return false;
    auto info = get_material_info_(id);
    if (!info)
        return std::unexpected(std::move(info.error()));
    return info->get().soil;
}

std::expected<ModId, StarException> MaterialDatabase::tilled_mod_for(MaterialId id) const {
    if (!is_real_material(id))
        return NO_MOD_ID;
    auto info = get_material_info_(id);
    if (!info)
        return std::unexpected(std::move(info.error()));
    return info->get().tillableMod;
}

std::expected<FallingBehavior, StarException>
MaterialDatabase::falling_behavior(MaterialId id) const {
    if (!is_real_material(id))
        return FallingBehavior::Stationary;
    auto info = get_material_info_(id);
    if (!info)
        return std::unexpected(std::move(info.error()));
    return info->get().fallingBehavior;
}

std::expected<bool, StarException> MaterialDatabase::supports_mod(MaterialId materialId,
                                                                  ModId modId) const {
    if (modId == NO_MOD_ID)
        return true;
    if (!is_real_material(materialId) || !is_real_mod(modId))
        return false;
    auto info = get_material_info_(materialId);
    if (!info)
        return std::unexpected(std::move(info.error()));
    return info->get().supportsMods;
}

std::size_t MaterialDatabase::meta_material_slot_(MaterialId id) {
    return id - FIRST_META_MATERIAL_ID;
}

bool MaterialDatabase::contains_meta_material_(MaterialId id) const {
    auto slot = meta_material_slot_(id);
    return slot < metaMaterials_.size() && metaMaterials_[slot];
}

void MaterialDatabase::set_meta_material_(MaterialId id, MetaMaterialInfo info) {
    auto slot = meta_material_slot_(id);
    if (slot >= metaMaterials_.size())
        metaMaterials_.resize(slot + 1);
    metaMaterialIndex_.try_emplace(info.name, id);
    metaMaterials_[slot] = std::make_unique<MetaMaterialInfo const>(std::move(info));
}

std::expected<void, StarException>
MaterialDatabase::register_material_(Assets const& assets, MaterialId id,
                                     std::unique_ptr<MaterialInfo> info) {
    auto const& path = info->asset.path;
    if (!is_real_material(id))
        return std::unexpected(
            MaterialException::format("materialId {} in '{}' is reserved for metamaterials", id,
                                      path));
    if (contains_material_(id)) {
        auto const& original = materials_[id]->asset.path;
        return std::unexpected(
            assets
                .with_original_declaration(MaterialException::format("Duplicate material id {} in "
                                                                     "'{}', first declared in '{}'",
                                                                     id, path, original),
                                           original, "Loading material"));
    }
    if (auto metaId = metaMaterialIndex_.maybe(info->name)) {
        auto const& meta = *metaMaterials_[meta_material_slot_(*metaId)];
        auto error =
            MaterialException::format("Duplicate material name '{}' in '{}', first declared in {}",
                                      info->name, path, meta_declaration(meta.sourceEntry));
        if (meta.sourceEntry == 0)
            return std::unexpected(std::move(error));
        return std::unexpected(assets.with_original_declaration(std::move(error),
                                                                META_MATERIAL_PATH,
                                                                "Loading metamaterials"));
    }
    auto [entry, inserted] = materialIndex_.try_emplace(info->name, id);
    if (!inserted) {
        auto const& original = materials_[entry->second]->asset.path;
        return std::unexpected(
            assets.with_original_declaration(MaterialException::
                                                 format("Duplicate material name '{}' in '{}', "
                                                        "first declared in '{}'",
                                                        info->name, path, original),
                                             original, "Loading material"));
    }
    if (id >= materials_.size())
        materials_.resize(id + 1);
    materials_[id] = std::move(info);
    return {};
}

std::expected<void, StarException> MaterialDatabase::register_mod_(Assets const& assets, ModId id,
                                                                   std::unique_ptr<ModInfo> info) {
    auto const& path = info->asset.path;
    if (!is_real_mod(id))
        return std::unexpected(
            MaterialException::format("modId {} in '{}' is reserved for metamods", id, path));
    if (contains_mod_(id)) {
        auto const& original = mods_[id]->asset.path;
        return std::unexpected(
            assets
                .with_original_declaration(MaterialException::format("Duplicate mod id {} in '{}', "
                                                                     "first declared in '{}'",
                                                                     id, path, original),
                                           original, "Loading material mod"));
    }
    if (metaModIndex_.contains_left(info->name))
        return std::unexpected(
            MaterialException::
                format("Duplicate mod name '{}' in '{}', first declared in the engine", info->name,
                       path));
    auto [entry, inserted] = modIndex_.try_emplace(info->name, id);
    if (!inserted) {
        auto const& original = mods_[entry->second]->asset.path;
        return std::unexpected(
            assets
                .with_original_declaration(MaterialException::format("Duplicate mod name '{}' in "
                                                                     "'{}', first declared in '{}'",
                                                                     info->name, path, original),
                                           original, "Loading material mod"));
    }
    if (id >= mods_.size())
        mods_.resize(id + 1);
    mods_[id] = std::move(info);
    return {};
}

std::expected<std::reference_wrapper<MaterialDatabase::MetaMaterialInfo const>, StarException>
MaterialDatabase::get_meta_material_info_(MaterialId id) const {
    if (!contains_meta_material_(id))
        return std::unexpected(MaterialException::format("No such metamaterial id: {}\n", id));
    return std::cref(*metaMaterials_[meta_material_slot_(id)]);
}

std::expected<std::reference_wrapper<MaterialDatabase::MaterialInfo const>, StarException>
MaterialDatabase::get_material_info_(MaterialId id) const {
    if (!contains_material_(id))
        return std::unexpected(MaterialException::format("No such material id: {}\n", id));
    return std::cref(*materials_[id]);
}

std::expected<std::reference_wrapper<MaterialDatabase::ModInfo const>, StarException>
MaterialDatabase::get_mod_info_(ModId id) const {
    if (!contains_mod_(id))
        return std::unexpected(MaterialException::format("No such mod id: {}\n", id));
    return std::cref(*mods_[id]);
}

}  // namespace Star
