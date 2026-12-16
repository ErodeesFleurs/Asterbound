import star.json;
import star.json_extra;
import star.id_map;
import star.game_types;
import star.strong_typedef;
import star.data_stream;
import star.string;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.casting;
import star.bi_map;
import star.rpc_promise;
import star.a_star;
import star.set;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.random;
import star.periodic_function;
import star.audio;
import star.map;
import star.logging;
import star.listener;
import std;
import star.format;
import star.parametric_function;
import star.multi_array_interpolator;
import star.multi_table;
import star.ordered_set;

import star.armors;
import star.lua_root;
import star.drawable;
import star.item_descriptor;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.item;
import star.status_types;
import star.status_effect_item;
import star.effect_source_item;
import star.previewable_item;
import star.damage_types;
import star.world_geometry;
import star.damage;
import star.light_source;
import star.entity;
import star.animation;
import star.particle;
import star.interaction_types;
import star.tile_damage;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_modification;
import star.force_regions;
import star.world;
import star.physics_entity;
import star.movement_controller;
import star.platformer_astar_types;
import star.anchorable_entity;
import star.game_timers;
import star.actor_movement_controller;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.tool_user_item;
import star.lua_components;
import star.fireable_item;
import star.swingable_item;
import star.asset_source;
import star.assets;
import star.animated_part_set;
import star.mixer;
import star.networked_animator;
import star.humanoid;
import star.root_base;
import star.configuration;
import star.root;
import star.image_metadata_database;
import star.uuid;
import star.lounging_entities;
import star.chat_action;
import star.chatty_entity;
import star.emote_entity;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.inspectable_entity;
import star.inventory_types;
import star.ai_types;
import star.entity_rendering_types;
import star.entity_rendering;
import star.player_types;
import star.lua_actor_movement_component;
import star.lua_animation_component;
import star.radio_message_database;
import star.player;
import star.stored_functions;

import star.math_common;
namespace Star {

extern std::expected<EnumMap<ArmorType>, StarException> const ARMOR_TYPE_NAMES =
    EnumMap<ArmorType>::create({{ArmorType::Head, "Head"},
                                {ArmorType::Chest, "Chest"},
                                {ArmorType::Legs, "Legs"},
                                {ArmorType::Back, "Back"}});

std::expected<void, StarException>
ArmorItem::initialize_armor(Json const& config, String const& directory, Json const& data) {
    auto initialized = initialize(config, directory, data);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto swingable = initialize_swingable(config);
    if (!swingable)
        return std::unexpected(std::move(swingable.error()));
    auto effects = refresh_status_effects_();
    if (!effects)
        return std::unexpected(std::move(effects.error()));
    auto sources = instance_value("effectSources", JsonArray()).and_then(json_to_string_set);
    if (!sources)
        return std::unexpected(std::move(sources.error()));
    effectSources_ = std::move(*sources);
    auto module = instance_value("techModule", "").and_then([](Json const& value) {
        return value.to_string();
    });
    if (!module)
        return std::unexpected(std::move(module.error()));
    techModule_ = std::move(*module);
    if (techModule_->empty())
        techModule_ = {};
    else
        techModule_ = AssetPath::relative_to(directory, *techModule_);
    auto directives = instance_value("directives", "").and_then([](Json const& value) {
        return value.to_string();
    });
    if (!directives)
        return std::unexpected(std::move(directives.error()));
    directives_ = *directives;
    auto fullbright = instance_value("fullbright", false).and_then([](Json const& value) {
        return value.to_bool();
    });
    if (!fullbright)
        return std::unexpected(std::move(fullbright.error()));
    fullbright_ = *fullbright;
    auto options =
        config.get_array("colorOptions", JsonArray{""}).and_then(color_directives_from_config);
    if (!options)
        return std::unexpected(std::move(options.error()));
    colorOptions_ = std::move(*options);
    if (!directives_) {
        auto index = instance_value("colorIndex", 0).and_then([](Json const& value) {
            return value.to_uint();
        });
        if (!index)
            return std::unexpected(std::move(index.error()));
        auto option = colorOptions_.wrap(*index);
        if (!option)
            return std::unexpected(std::move(option.error()));
        directives_ = "?" + option->get();
    }
    auto icons = refresh_icon_drawables_();
    if (!icons)
        return std::unexpected(std::move(icons.error()));
    auto flipValue = instance_value_of_type("flipDirectives", Json::Type::String);
    if (!flipValue)
        return std::unexpected(std::move(flipValue.error()));
    if (*flipValue) {
        auto flipDirectives = flipValue->to_string();
        if (!flipDirectives)
            return std::unexpected(std::move(flipDirectives.error()));
        auto directivesStr = directives_.maybe_string();
        auto append = flipDirectives->starts_with('+');
        if (!append)
            return std::unexpected(std::move(append.error()));
        if (*append && directivesStr) {
            auto suffix = flipDirectives->substr(1);
            if (!suffix)
                return std::unexpected(std::move(suffix.error()));
            flipDirectives_ = Directives(directivesStr->get() + *suffix);
        } else {
            flipDirectives_ = Directives(std::move(*flipDirectives));
        }
    }
    auto bypass = instance_value_of_type("bypassNude", Json::Type::Bool, false)
                      .and_then([](Json const& value) { return value.to_bool(); });
    if (!bypass)
        return std::unexpected(std::move(bypass.error()));
    bypassNude_ = *bypass;
    auto hideSlots = instance_value_of_type("hideInVanillaSlots", Json::Type::Bool, false)
                         .and_then([](Json const& value) { return value.to_bool(); });
    if (!hideSlots)
        return std::unexpected(std::move(hideSlots.error()));
    hideInVanillaSlots_ = *hideSlots;
    auto hiddenTypes = instance_value_of_type("armorTypesToHide", Json::Type::Array);
    if (!hiddenTypes)
        return std::unexpected(std::move(hiddenTypes.error()));
    if (*hiddenTypes) {
        auto types = hiddenTypes->to_array();
        if (!types)
            return std::unexpected(std::move(types.error()));
        armorTypesToHide_.emplace();
        for (auto const& value : *types) {
            if (!value.is_type(Json::Type::String))
                continue;
            auto name = value.to_string();
            if (!name)
                return std::unexpected(std::move(name.error()));
            if (!ARMOR_TYPE_NAMES)
                return std::unexpected(ARMOR_TYPE_NAMES.error());
            auto type = ARMOR_TYPE_NAMES->find_left_ref(*name);
            if (!type)
                return std::unexpected(std::move(type.error()));
            if (*type)
                armorTypesToHide_->add((*type)->get());
        }
    }
    auto hideBody = config.get_bool("hideBody", false);
    if (!hideBody)
        return std::unexpected(std::move(hideBody.error()));
    hideBody_ = *hideBody;
    auto cosmeticEffects = config.get_bool("statusEffectsInCosmeticSlots", false);
    if (!cosmeticEffects)
        return std::unexpected(std::move(cosmeticEffects.error()));
    statusEffectsInCosmeticSlot_ = *cosmeticEffects;
    return {};
}

std::expected<List<PersistentStatusEffect>, StarException> ArmorItem::status_effects() const {
    return statusEffects_;
}

bool ArmorItem::status_effects_in_cosmetic_slot() const noexcept {
    return statusEffectsInCosmeticSlot_;
}

List<PersistentStatusEffect> const& ArmorItem::cosmetic_status_effects() const& noexcept {
    return cosmeticStatusEffects_;
}

std::expected<StringSet, StarException> ArmorItem::effect_sources() const {
    return effectSources_;
}

std::expected<List<Drawable>, StarException> ArmorItem::drawables() const {
    auto drawables = icon_drawables();
    if (!drawables)
        return std::unexpected(std::move(drawables.error()));
    Drawable::scale_all(*drawables, 1.0f / TILE_PIXELS);
    Drawable::translate_all(*drawables, -hand_position() / TILE_PIXELS);
    return drawables;
}

std::expected<float, StarException> ArmorItem::get_angle(float) {
    return -25.0f * constants::DEGREES_TO_RADIANS;
}

std::expected<void, StarException> ArmorItem::fire(FireMode, bool, bool) {
    return {};
}
std::expected<void, StarException> ArmorItem::fire_triggered() {
    return {};
}

List<String> const& ArmorItem::color_options() {
    return colorOptions_;
}

Directives const& ArmorItem::directives(bool flip) const {
    return (flip && flipDirectives_) ? *flipDirectives_ : directives_;
}

bool ArmorItem::fullbright() const {
    return fullbright_;
}

bool ArmorItem::flipping() const {
    return flipDirectives_.has_value();
}

bool ArmorItem::visible(bool extraCosmetic) const {
    return extraCosmetic || !hideInVanillaSlots_;
}

HashSet<ArmorType> const& ArmorItem::armor_types_to_hide() {
    if (!armorTypesToHide_) {
        armorTypesToHide_.emplace();
        armorTypesToHide_->add(armor_type());
    }
    return *armorTypesToHide_;
}

bool ArmorItem::hide_body() const {
    return hideBody_;
}

bool ArmorItem::bypass_nude() const {
    return bypassNude_;
}

std::optional<String> const& ArmorItem::tech_module() const {
    return techModule_;
}

std::expected<void, StarException> ArmorItem::refresh_icon_drawables_() {
    auto drawables = icon_drawables();
    if (!drawables)
        return std::unexpected(std::move(drawables.error()));
    for (auto& drawable : *drawables) {
        if (drawable.is_image()) {
            auto metadata = root().content().get<ImageMetadataDatabase>();
            if (!metadata)
                return std::unexpected(std::move(metadata.error()));
            auto removed = drawable.image_part().remove_directives(**metadata, true);
            if (!removed)
                return std::unexpected(std::move(removed.error()));
            auto added = drawable.image_part().add_directives(**metadata, directives_, true);
            if (!added)
                return std::unexpected(std::move(added.error()));
        }
    }
    return set_icon_drawables(std::move(*drawables));
}

std::expected<void, StarException> ArmorItem::refresh_status_effects_() {
    auto appendEffects = [](List<PersistentStatusEffect>& target,
                            Json const& source) -> std::expected<void, StarException> {
        auto values = source.array_ref();
        if (!values)
            return std::unexpected(std::move(values.error()));
        target.reserve(target.size() + values->get().size());
        for (auto const& value : values->get()) {
            auto effect = json_to_persistent_status_effect(value);
            if (!effect)
                return std::unexpected(std::move(effect.error()));
            target.push_back(std::move(*effect));
        }
        return {};
    };
    static Json const emptyEffects = JsonArray{};
    for (auto const& [key, target] :
         {std::pair{std::string_view("statusEffects"), std::ref(statusEffects_)},
          std::pair{std::string_view("cosmeticStatusEffects"), std::ref(cosmeticStatusEffects_)}}) {
        auto source = instance_value(key, emptyEffects);
        if (!source)
            return std::unexpected(std::move(source.error()));
        target.get().clear();
        if (auto appended = appendEffects(target.get(), *source); !appended)
            return appended;
    }
    auto leveled = instance_value("leveledStatusEffects", Json());
    if (!leveled)
        return std::unexpected(std::move(leveled.error()));
    if (*leveled) {
        auto database = root().content().get<FunctionDatabase>();
        if (!database)
            return std::unexpected(std::move(database.error()));
        auto level =
            instance_value("level", 1).and_then([](Json const& value) { return value.to_float(); });
        if (!level)
            return std::unexpected(std::move(level.error()));
        auto values = leveled->array_ref();
        if (!values)
            return std::unexpected(std::move(values.error()));
        statusEffects_.reserve(statusEffects_.size() + values->get().size());
        for (auto const& effectConfig : values->get()) {
            auto name = effectConfig.get_string("levelFunction");
            if (!name)
                return std::unexpected(std::move(name.error()));
            auto factor = (*database)->evaluate(*name, *level);
            if (!factor)
                return std::unexpected(std::move(factor.error()));
            auto statModifier = json_to_stat_modifier(effectConfig);
            if (!statModifier)
                return std::unexpected(std::move(statModifier.error()));
            if (std::holds_alternative<StatBaseMultiplier>(*statModifier)) {
                auto& modifier = std::get<StatBaseMultiplier>(*statModifier);
                modifier.baseMultiplier = 1 + (modifier.baseMultiplier - 1) * *factor;
            } else if (std::holds_alternative<StatValueModifier>(*statModifier)) {
                std::get<StatValueModifier>(*statModifier).value *= *factor;
            } else if (std::holds_alternative<StatEffectiveMultiplier>(*statModifier)) {
                auto& modifier = std::get<StatEffectiveMultiplier>(*statModifier);
                modifier.effectiveMultiplier = 1 + (modifier.effectiveMultiplier - 1) * *factor;
            }
            statusEffects_.push_back(std::move(*statModifier));
        }
    }
    auto augment = instance_value("currentAugment", Json());
    if (!augment)
        return std::unexpected(std::move(augment.error()));
    if (*augment) {
        auto values = augment->find("effects");
        if (!values)
            return std::unexpected(std::move(values.error()));
        if (*values && !(*values)->get().is_null())
            return appendEffects(statusEffects_, (*values)->get());
    }
    return {};
}

std::expected<std::shared_ptr<HeadArmor>, StarException>
HeadArmor::create(Root& root, Json const& config, String const& directory, Json const& data) {
    auto item = std::shared_ptr<HeadArmor>(new HeadArmor(root));
    auto initialized = item->initialize_armor(config, directory, data);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto male = config.get_string("maleFrames");
    if (!male)
        return std::unexpected(std::move(male.error()));
    item->maleImage_ = AssetPath::relative_to(directory, *male);
    auto female = config.get_string("femaleFrames");
    if (!female)
        return std::unexpected(std::move(female.error()));
    item->femaleImage_ = AssetPath::relative_to(directory, *female);
    auto mask =
        item->instance_value("mask").and_then([](Json const& value) { return value.to_string(); });
    if (!mask)
        return std::unexpected(std::move(mask.error()));
    if (!mask->empty()) {
        auto contains = mask->contains("?");
        if (!contains)
            return std::unexpected(std::move(contains.error()));
        if (!*contains)
            item->maskDirectives_ = "?addmask=" + AssetPath::relative_to(directory, *mask) + ";0;0";
        else
            item->maskDirectives_ = *mask;
    } else {
        item->maskDirectives_ = *mask;
    }
    return item;
}

std::expected<std::shared_ptr<Item>, StarException> HeadArmor::clone() const {
    return std::make_shared<HeadArmor>(*this);
}

ArmorType HeadArmor::armor_type() const {
    return ArmorType::Head;
}

String const& HeadArmor::frameset(Gender gender) const {
    if (gender == Gender::Male)
        return maleImage_;
    else
        return femaleImage_;
}

Directives const& HeadArmor::mask_directives() const {
    return maskDirectives_;
}

std::expected<List<Drawable>, StarException>
HeadArmor::preview(std::optional<std::reference_wrapper<TileDrawer>>,
                   std::shared_ptr<Player> const& viewer) const {
    Gender gender = viewer ? viewer->gender() : Gender::Male;
    auto humanoid =
        viewer ? std::expected<std::shared_ptr<Humanoid>, StarException>(viewer->humanoid())
               : Humanoid::make_dummy(root(), gender);
    if (!humanoid)
        return std::unexpected(std::move(humanoid.error()));
    return (*humanoid)->render_dummy(gender, std::cref(*this), std::nullopt, std::nullopt,
                                     std::nullopt);
}

std::expected<std::shared_ptr<ChestArmor>, StarException>
ChestArmor::create(Root& root, Json const& config, String const& directory, Json const& data) {
    auto item = std::shared_ptr<ChestArmor>(new ChestArmor(root));
    auto initialized = item->initialize_armor(config, directory, data);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto male = config.get("maleFrames");
    if (!male)
        return std::unexpected(std::move(male.error()));
    for (auto const& [key, target] :
         {std::pair{std::string_view("body"), std::ref(item->maleBodyImage_)},
          std::pair{std::string_view("frontSleeve"), std::ref(item->maleFrontSleeveImage_)},
          std::pair{std::string_view("backSleeve"), std::ref(item->maleBackSleeveImage_)}}) {
        auto path = male->get_string(key);
        if (!path)
            return std::unexpected(std::move(path.error()));
        target.get() = AssetPath::relative_to(directory, *path);
    }
    auto female = config.get("femaleFrames");
    if (!female)
        return std::unexpected(std::move(female.error()));
    for (auto const& [key, target] :
         {std::pair{std::string_view("body"), std::ref(item->femaleBodyImage_)},
          std::pair{std::string_view("frontSleeve"), std::ref(item->femaleFrontSleeveImage_)},
          std::pair{std::string_view("backSleeve"), std::ref(item->femaleBackSleeveImage_)}}) {
        auto path = female->get_string(key);
        if (!path)
            return std::unexpected(std::move(path.error()));
        target.get() = AssetPath::relative_to(directory, *path);
    }
    return item;
}

std::expected<std::shared_ptr<Item>, StarException> ChestArmor::clone() const {
    return std::make_shared<ChestArmor>(*this);
}

ArmorType ChestArmor::armor_type() const {
    return ArmorType::Chest;
}

String const& ChestArmor::body_frameset(Gender gender) const {
    if (gender == Gender::Male)
        return maleBodyImage_;
    else
        return femaleBodyImage_;
}

String const& ChestArmor::front_sleeve_frameset(Gender gender) const {
    if (gender == Gender::Male)
        return maleFrontSleeveImage_;
    else
        return femaleFrontSleeveImage_;
}

String const& ChestArmor::back_sleeve_frameset(Gender gender) const {
    if (gender == Gender::Male)
        return maleBackSleeveImage_;
    else
        return femaleBackSleeveImage_;
}

std::expected<List<Drawable>, StarException>
ChestArmor::preview(std::optional<std::reference_wrapper<TileDrawer>>,
                    std::shared_ptr<Player> const& viewer) const {
    Gender gender = viewer ? viewer->gender() : Gender::Male;
    auto humanoid =
        viewer ? std::expected<std::shared_ptr<Humanoid>, StarException>(viewer->humanoid())
               : Humanoid::make_dummy(root(), gender);
    if (!humanoid)
        return std::unexpected(std::move(humanoid.error()));
    return (*humanoid)->render_dummy(gender, std::nullopt, std::cref(*this), std::nullopt,
                                     std::nullopt);
}

std::expected<std::shared_ptr<LegsArmor>, StarException>
LegsArmor::create(Root& root, Json const& config, String const& directory, Json const& data) {
    auto item = std::shared_ptr<LegsArmor>(new LegsArmor(root));
    auto initialized = item->initialize_armor(config, directory, data);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto male = config.get_string("maleFrames");
    if (!male)
        return std::unexpected(std::move(male.error()));
    item->maleImage_ = AssetPath::relative_to(directory, *male);
    auto female = config.get_string("femaleFrames");
    if (!female)
        return std::unexpected(std::move(female.error()));
    item->femaleImage_ = AssetPath::relative_to(directory, *female);
    return item;
}

std::expected<std::shared_ptr<Item>, StarException> LegsArmor::clone() const {
    return std::make_shared<LegsArmor>(*this);
}

ArmorType LegsArmor::armor_type() const {
    return ArmorType::Legs;
}

String const& LegsArmor::frameset(Gender gender) const {
    if (gender == Gender::Male)
        return maleImage_;
    else
        return femaleImage_;
}

std::expected<List<Drawable>, StarException>
LegsArmor::preview(std::optional<std::reference_wrapper<TileDrawer>>,
                   std::shared_ptr<Player> const& viewer) const {
    Gender gender = viewer ? viewer->gender() : Gender::Male;
    auto humanoid =
        viewer ? std::expected<std::shared_ptr<Humanoid>, StarException>(viewer->humanoid())
               : Humanoid::make_dummy(root(), gender);
    if (!humanoid)
        return std::unexpected(std::move(humanoid.error()));
    return (*humanoid)->render_dummy(gender, std::nullopt, std::nullopt, std::cref(*this),
                                     std::nullopt);
}

std::expected<std::shared_ptr<BackArmor>, StarException>
BackArmor::create(Root& root, Json const& config, String const& directory, Json const& data) {
    auto item = std::shared_ptr<BackArmor>(new BackArmor(root));
    auto initialized = item->initialize_armor(config, directory, data);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto male = config.get_string("maleFrames");
    if (!male)
        return std::unexpected(std::move(male.error()));
    item->maleImage_ = AssetPath::relative_to(directory, *male);
    auto female = config.get_string("femaleFrames");
    if (!female)
        return std::unexpected(std::move(female.error()));
    item->femaleImage_ = AssetPath::relative_to(directory, *female);
    return item;
}

std::expected<std::shared_ptr<Item>, StarException> BackArmor::clone() const {
    return std::make_shared<BackArmor>(*this);
}

ArmorType BackArmor::armor_type() const {
    return ArmorType::Back;
}

String const& BackArmor::frameset(Gender gender) const {
    if (gender == Gender::Male)
        return maleImage_;
    else
        return femaleImage_;
}

std::expected<List<Drawable>, StarException>
BackArmor::preview(std::optional<std::reference_wrapper<TileDrawer>>,
                   std::shared_ptr<Player> const& viewer) const {
    Gender gender = viewer ? viewer->gender() : Gender::Male;
    auto humanoid =
        viewer ? std::expected<std::shared_ptr<Humanoid>, StarException>(viewer->humanoid())
               : Humanoid::make_dummy(root(), gender);
    if (!humanoid)
        return std::unexpected(std::move(humanoid.error()));
    return (*humanoid)->render_dummy(gender, std::nullopt, std::nullopt, std::nullopt,
                                     std::cref(*this));
}

}  // namespace Star
