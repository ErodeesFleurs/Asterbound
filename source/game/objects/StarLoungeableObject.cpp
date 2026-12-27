import star.format;
import star.json;
import star.json_codec;
import star.json_extra;
import star.id_map;
import star.string;
import star.data_stream;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.casting;
import star.vector;
import star.game_types;
import star.strong_typedef;
import star.bi_map;
import star.math_common;
import star.random;
import star.periodic;
import star.periodic_function;
import star.set;
import star.lua;
import star.audio;
import star.map;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.memory;

import star.lua_root;
import star.lua_components;
import star.lua_animation_component;
import star.tile_damage;
import star.interaction_types;
import star.item_descriptor;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.status_effect_entity;
import star.scripted_entity;
import star.chat_action;
import star.chatty_entity;
import star.wiring;
import star.wire_entity;
import star.inspectable_entity;
import star.animated_part_set;
import star.animation;
import star.particle;
import star.mixer;
import star.networked_animator;
import star.entity_rendering;
import star.object;
import star.drawable;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.light_source;
import star.entity;
import star.anchorable_entity;
import star.entity_rendering_types;
import star.lounging_entities;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.image_metadata_database;

import star.loungeable_object;
import star.object_database;

namespace Star {

LoungeableObject::LoungeableObject(ConstructionKey, Root& root)
    : Entity(root),
      Object(root),
      sitFlipDirection_(false),
      sitOrientation_{},
      sitAngle_(0),
      flipImages_(false) {}

std::expected<std::shared_ptr<LoungeableObject>, StarException>
LoungeableObject::create(Root& rootContext, std::shared_ptr<ObjectConfig const> config,
                         Json const& parameters) {
    auto object = std::make_shared<LoungeableObject>(ConstructionKey{}, rootContext);
    if (auto initialized = object->initialize(std::move(config), parameters); !initialized)
        return std::unexpected(std::move(initialized.error()));
    object->interactive.set(true);
    object->nativeTile = true;
    return object;
}

std::expected<void, StarException> LoungeableObject::render(RenderCallback& renderCallback) {
    if (auto rendered = Object::render(renderCallback); !rendered)
        return rendered;
    if (!sitCoverImage_.empty()) {
        auto loungingResult = entities_lounging();
        if (!loungingResult)
            return std::unexpected(std::move(loungingResult.error()));
        if (!loungingResult->empty()) {
            if (auto orientation = current_orientation()) {
                auto metadataResult = root().content().get<ImageMetadataDatabase>();
                if (!metadataResult)
                    return std::unexpected(std::move(metadataResult.error()));
                auto metadata = std::move(*metadataResult);
                auto drawableResult =
                    Drawable::make_image(*metadata, sitCoverImage_, 1.0f / TILE_PIXELS, false,
                                         position() + orientation->imagePosition);
                if (!drawableResult)
                    return std::unexpected(std::move(drawableResult.error()));
                auto drawable = std::move(*drawableResult);
                if (flipImages_) {
                    auto boundsResult = drawable.bound_box(*metadata, false);
                    if (!boundsResult)
                        return std::unexpected(std::move(boundsResult.error()));
                    drawable.scale(Vec2F(-1, 1), boundsResult->center());
                }
                if (auto added =
                        renderCallback.add_drawable(std::move(drawable), RENDER_LAYER_OBJECT + 2);
                    !added)
                    return added;
            }
        }
    }
    return {};
}

std::expected<InteractAction, StarException>
LoungeableObject::interact(InteractRequest const& request) {
    auto resultResult = Object::interact(request);
    if (!resultResult)
        return resultResult;
    auto result = std::move(*resultResult);
    if (result.type == InteractActionType::None && !sitPositions_.empty()) {
        std::optional<std::size_t> index;
        Vec2F offset = direction() == Direction::Right ? position() - request.interactPosition
                                                       : request.interactPosition - position();
        for (std::size_t i = 0; i < sitPositions_.size(); ++i) {
            if (!index || vmag(sitPositions_[i] + offset) < vmag(sitPositions_[*index] + offset))
                index = i;
        }
        return InteractAction(InteractActionType::SitDown, entity_id(), *index);
    }
    return result;
}

std::size_t LoungeableObject::anchor_count() const {
    return sitPositions_.size();
}

std::expected<std::shared_ptr<LoungeAnchor const>, StarException>
LoungeableObject::lounge_anchor(std::size_t positionIndex) const {
    if (positionIndex >= sitPositions_.size())
        return std::shared_ptr<LoungeAnchor const>();

    auto loungeAnchor = std::make_shared<LoungeAnchor>();

    loungeAnchor->suppressTools = false;
    loungeAnchor->controllable = false;
    loungeAnchor->direction = sitFlipDirection_ ? -direction() : direction();

    loungeAnchor->position = sitPositions_[positionIndex];
    if (loungeAnchor->direction == Direction::Left)
        loungeAnchor->position[0] *= -1;
    loungeAnchor->position += position();

    loungeAnchor->exitBottomPosition =
        Vec2F(loungeAnchor->position[0], position()[1] + volume().bounding_box().min()[1]);

    loungeAnchor->angle = sitAngle_;
    if (loungeAnchor->direction == Direction::Left)
        loungeAnchor->angle *= -1;

    loungeAnchor->orientation = sitOrientation_;
    // Layer all anchored entities one above the object layer, in top to bottom
    // order based on the anchor index.
    loungeAnchor->loungeRenderLayer = RENDER_LAYER_OBJECT + sitPositions_.size() - positionIndex;

    loungeAnchor->statusEffects = sitStatusEffects_;
    loungeAnchor->effectEmitters = sitEffectEmitters_;
    loungeAnchor->emote = sitEmote_;
    loungeAnchor->dance = sitDance_;
    loungeAnchor->armorCosmeticOverrides = sitArmorCosmeticOverrides_;
    loungeAnchor->cursorOverride = sitCursorOverride_;

    return loungeAnchor;
}

std::expected<void, StarException>
LoungeableObject::set_orientation_index(std::size_t orientationIndex) {
    if (auto updated = Object::set_orientation_index(orientationIndex); !updated)
        return updated;
    if (orientationIndex != npos) {
        auto positionConfigResult = config_value("sitPosition");
        if (!positionConfigResult)
            return std::unexpected(std::move(positionConfigResult.error()));
        auto positionConfig = std::move(*positionConfigResult);
        if (positionConfig) {
            auto positionResult = positionConfig.as<Vec2F>();
            if (!positionResult)
                return std::unexpected(std::move(positionResult.error()));
            auto position = std::move(*positionResult);
            sitPositions_ = {position / TILE_PIXELS};
        } else {
            auto positionsConfigResult = config_value("sitPositions");
            if (!positionsConfigResult)
                return std::unexpected(std::move(positionsConfigResult.error()));
            auto positionsConfig = std::move(*positionsConfigResult);
            if (positionsConfig) {
                auto positionsResult = positionsConfig.as<JsonArray>();
                if (!positionsResult)
                    return std::unexpected(std::move(positionsResult.error()));
                auto positions = std::move(*positionsResult);
                sitPositions_.clear();
                for (auto const& value : positions) {
                    auto positionResult = value.as<Vec2F>();
                    if (!positionResult)
                        return std::unexpected(std::move(positionResult.error()));
                    auto position = std::move(*positionResult);
                    sitPositions_.push_back(position / TILE_PIXELS);
                }
            }
        }
        auto sitFlipDirectionConfigResult = config_value("sitFlipDirection", false);
        if (!sitFlipDirectionConfigResult)
            return std::unexpected(std::move(sitFlipDirectionConfigResult.error()));
        auto sitFlipDirectionResult = sitFlipDirectionConfigResult->as<bool>();
        if (!sitFlipDirectionResult)
            return std::unexpected(std::move(sitFlipDirectionResult.error()));
        sitFlipDirection_ = std::move(*sitFlipDirectionResult);
        auto sitAngleConfigResult = config_value("sitAngle", 0);
        if (!sitAngleConfigResult)
            return std::unexpected(std::move(sitAngleConfigResult.error()));
        auto sitAngleResult = sitAngleConfigResult->as<float>();
        if (!sitAngleResult)
            return std::unexpected(std::move(sitAngleResult.error()));
        auto sitAngle = std::move(*sitAngleResult);
        sitAngle_ = sitAngle * std::numbers::pi / 180.0f;
        auto sitCoverImageConfigResult = config_value("sitCoverImage", "");
        if (!sitCoverImageConfigResult)
            return std::unexpected(std::move(sitCoverImageConfigResult.error()));
        auto sitCoverImageResult = sitCoverImageConfigResult->as<String>();
        if (!sitCoverImageResult)
            return std::unexpected(std::move(sitCoverImageResult.error()));
        sitCoverImage_ = std::move(*sitCoverImageResult);
        auto flipImagesConfigResult = config_value("flipImages", false);
        if (!flipImagesConfigResult)
            return std::unexpected(std::move(flipImagesConfigResult.error()));
        auto flipImagesResult = flipImagesConfigResult->as<bool>();
        if (!flipImagesResult)
            return std::unexpected(std::move(flipImagesResult.error()));
        flipImages_ = std::move(*flipImagesResult);
        auto sitEmoteConfigResult = config_value("sitEmote");
        if (!sitEmoteConfigResult)
            return std::unexpected(std::move(sitEmoteConfigResult.error()));
        auto sitEmoteResult = sitEmoteConfigResult->opt<String>();
        if (!sitEmoteResult)
            return std::unexpected(std::move(sitEmoteResult.error()));
        sitEmote_ = std::move(*sitEmoteResult);
        auto sitDanceConfigResult = config_value("sitDance");
        if (!sitDanceConfigResult)
            return std::unexpected(std::move(sitDanceConfigResult.error()));
        auto sitDanceResult = sitDanceConfigResult->opt<String>();
        if (!sitDanceResult)
            return std::unexpected(std::move(sitDanceResult.error()));
        sitDance_ = std::move(*sitDanceResult);
        auto sitArmorCosmeticOverridesConfigResult =
            config_value("sitArmorCosmeticOverrides", JsonObject());
        if (!sitArmorCosmeticOverridesConfigResult)
            return std::unexpected(std::move(sitArmorCosmeticOverridesConfigResult.error()));
        auto sitArmorCosmeticOverridesResult =
            sitArmorCosmeticOverridesConfigResult->as<JsonObject>();
        if (!sitArmorCosmeticOverridesResult)
            return std::unexpected(std::move(sitArmorCosmeticOverridesResult.error()));
        sitArmorCosmeticOverrides_ = std::move(*sitArmorCosmeticOverridesResult);
        auto sitCursorOverrideConfigResult = config_value("sitCursorOverride");
        if (!sitCursorOverrideConfigResult)
            return std::unexpected(std::move(sitCursorOverrideConfigResult.error()));
        auto sitCursorOverrideResult = sitCursorOverrideConfigResult->opt<String>();
        if (!sitCursorOverrideResult)
            return std::unexpected(std::move(sitCursorOverrideResult.error()));
        sitCursorOverride_ = std::move(*sitCursorOverrideResult);
        auto orientationConfigResult = config_value("sitOrientation", "sit");
        if (!orientationConfigResult)
            return std::unexpected(std::move(orientationConfigResult.error()));
        auto orientationName = orientationConfigResult->string_ref();
        if (!orientationName)
            return std::unexpected(std::move(orientationName.error()));
        auto orientation = enum_value<LOUNGE_ORIENTATION_NAMES>(orientationName->get());
        if (!orientation)
            return std::unexpected(std::move(orientation.error()));
        sitOrientation_ = *orientation;
        auto effectsConfigResult = config_value("sitStatusEffects", JsonArray());
        if (!effectsConfigResult)
            return std::unexpected(std::move(effectsConfigResult.error()));
        auto effectsResult = effectsConfigResult->as<JsonArray>();
        if (!effectsResult)
            return std::unexpected(std::move(effectsResult.error()));
        auto effects = std::move(*effectsResult);
        List<PersistentStatusEffect> parsedEffects;
        for (auto const& effect : effects) {
            auto parsedResult = json_to_persistent_status_effect(effect);
            if (!parsedResult)
                return std::unexpected(std::move(parsedResult.error()));
            parsedEffects.push_back(std::move(*parsedResult));
        }
        sitStatusEffects_ = std::move(parsedEffects);
        auto emittersConfigResult = config_value("sitEffectEmitters", JsonArray());
        if (!emittersConfigResult)
            return std::unexpected(std::move(emittersConfigResult.error()));
        auto emittersResult = emittersConfigResult->as<StringSet>();
        if (!emittersResult)
            return std::unexpected(std::move(emittersResult.error()));
        sitEffectEmitters_ = std::move(*emittersResult);
    }
    return {};
}

}  // namespace Star
