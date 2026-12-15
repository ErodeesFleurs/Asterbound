import std;
import star.json;
import star.json_extra;
import star.list;
import star.rect;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.vector;
import star.casting;
import star.input_event;
import star.color;
import star.font;
import star.bi_map;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.string;
import star.text;
import star.listener;
import star.game_types;
import star.set;
import star.audio;
import star.map;
import star.id_map;
import star.rpc_promise;
import star.strong_typedef;
import star.a_star;
import star.ordered_set;
import star.random;
import star.periodic_function;

import star.application;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;
import star.image;
import star.application_controller;
import star.renderer;
import star.lua_root;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.uuid;
import star.item_descriptor;
import star.animation;
import star.particle;
import star.animated_part_set;
import star.light_source;
import star.networked_animator;
import star.humanoid;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.entity;
import star.interaction_types;
import star.tile_damage;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_modification;
import star.force_regions;
import star.world;
import star.physics_entity;
import star.anchorable_entity;
import star.mobile_entity;
import star.actor_entity;
import star.tool_user_entity;
import star.lounging_entities;
import star.chat_action;
import star.chatty_entity;
import star.emote_entity;
import star.portrait_entity;
import star.damage_bar_entity;
import star.nametag_entity;
import star.inspectable_entity;
import star.inventory_types;
import star.movement_controller;
import star.platformer_astar_types;
import star.game_timers;
import star.actor_movement_controller;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.ai_types;
import star.entity_rendering_types;
import star.entity_rendering;
import star.player_types;
import star.lua_components;
import star.lua_actor_movement_component;
import star.lua_animation_component;
import star.radio_message_database;
import star.player;
import star.font_texture_group;
import star.anchor_types;
import star.text_painter;
import star.drawable;
import star.asset_texture_group;
import star.drawable_painter;
import star.gui_types;
import star.key_bindings;
import star.mixer;
import star.gui_context;
import star.widget;
import star.portrait_widget;

import star.image_metadata_database;

import star.format;
namespace Star {

PortraitWidget::PortraitWidget(GuiContext& context, std::shared_ptr<PortraitEntity> entity,
                               PortraitMode mode, float scale)
    : Widget(context),
      entity_(std::move(entity)),
      portraitMode_(mode),
      scale_(scale),
      renderHumanoid_(false),
      iconMode_(false) {}

std::expected<std::shared_ptr<PortraitWidget>, StarException>
PortraitWidget::create(GuiContext& context, std::shared_ptr<PortraitEntity> entity,
                       PortraitMode mode) {
    return create_(context, std::move(entity), mode, 1.0f);
}

std::expected<std::shared_ptr<PortraitWidget>, StarException>
PortraitWidget::create_scaled(GuiContext& context, float scale) {
    return create_(context, {}, PortraitMode::Full, scale);
}

std::expected<std::shared_ptr<PortraitWidget>, StarException>
PortraitWidget::create_(GuiContext& context, std::shared_ptr<PortraitEntity> entity,
                        PortraitMode mode, float scale) {
    auto widget =
        std::shared_ptr<PortraitWidget>(new PortraitWidget(context, std::move(entity), mode, scale));
    auto result = widget->init_();
    if (!result)
        return std::unexpected(std::move(result.error()));
    return widget;
}

RectI PortraitWidget::get_scissor_rect() const {
    return no_scissor();
}

std::expected<void, StarException> PortraitWidget::render_impl() {
    auto& gui = context();
    auto position = screen_position();
    if (iconMode_ || !entity_) {
        auto metadata = gui.root().image_metadata_database();
        if (!metadata)
            return std::unexpected(std::move(metadata.error()));
        if (iconMode_) {
            auto imageSize = (*metadata)->image_size(iconImage_);
            if (!imageSize)
                return std::unexpected(std::move(imageSize.error()));
            if (auto result = gui.draw_interface_quad(iconImage_, Vec2F(position), scale_); !result)
                return result;
            position += Vec2I(scale_ * Vec2F(*imageSize) / 2) + iconOffset_;
        }
        if (!entity_) {
            auto const& image =
                portraitMode_ == PortraitMode::Bust || portraitMode_ == PortraitMode::Head
                    ? noEntityImagePart_
                    : noEntityImageFull_;
            auto imageSize = (*metadata)->image_size(image);
            if (!imageSize)
                return std::unexpected(std::move(imageSize.error()));
            position -= Vec2I(scale_ * Vec2F(*imageSize) * 0.5f);
            return gui.draw_interface_quad(image, Vec2F(position), scale_);
        }
    }

    std::shared_ptr<Humanoid> humanoid;
    if (renderHumanoid_) {
        if (auto player = as_ref<Player>(*entity_); player && !player->get().is_perma_dead())
            humanoid = player->get().humanoid();
    }
    auto portrait = humanoid ? humanoid->render(false, false) : entity_->portrait(portraitMode_);
    if (!portrait)
        return std::unexpected(std::move(portrait.error()));
    auto const scale = humanoid ? scale_ * TILE_PIXELS : scale_;
    Vec2F const origin(position);
    for (auto& drawable : *portrait) {
        drawable.scale(scale);
        if (auto result = gui.draw_interface_drawable(drawable, origin); !result)
            return result;
    }
    return {};
}

std::expected<void, StarException> PortraitWidget::init_() {
    auto assets = context().root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto fullJson = (*assets)->json("/interface.config:portraitNullPlayerImageFull");
    if (!fullJson)
        return std::unexpected(std::move(fullJson.error()));
    auto full = fullJson->to_string();
    if (!full)
        return std::unexpected(std::move(full.error()));
    noEntityImageFull_ = AssetPath(*full);
    auto partJson = (*assets)->json("/interface.config:portraitNullPlayerImagePart");
    if (!partJson)
        return std::unexpected(std::move(partJson.error()));
    auto part = partJson->to_string();
    if (!part)
        return std::unexpected(std::move(part.error()));
    noEntityImagePart_ = AssetPath(*part);
    auto iconJson = (*assets)->json("/interface.config:portraitIconImage");
    if (!iconJson)
        return std::unexpected(std::move(iconJson.error()));
    auto icon = iconJson->to_string();
    if (!icon)
        return std::unexpected(std::move(icon.error()));
    iconImage_ = AssetPath(*icon);
    auto offsetJson = (*assets)->json("/interface.config:portraitIconOffset");
    if (!offsetJson)
        return std::unexpected(std::move(offsetJson.error()));
    auto offset = json_to_vec2i(*offsetJson);
    if (!offset)
        return std::unexpected(std::move(offset.error()));
    iconOffset_ = *offset;
    return update_size_(entity_);
}

std::expected<void, StarException>
PortraitWidget::set_entity(std::shared_ptr<PortraitEntity> entity) {
    if (auto result = update_size_(entity); !result)
        return result;
    entity_ = std::move(entity);
    return {};
}

std::expected<void, StarException>
PortraitWidget::set_preview(std::shared_ptr<PortraitEntity> entity, Metrics& metrics) {
    auto player = entity ? as_ref<Player>(*entity) : std::nullopt;
    if (!player || iconMode_ || player->get().in_world() || player->get().invisible()) {
        metrics = {};
        return set_entity(std::move(entity));
    }

    auto& root = context().root();
    auto const generation = root.assets_generation();
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto const epoch = (*assets)->reload_epoch();
    bool const dead = player->get().is_perma_dead();
    if (metrics.generation_ == generation && metrics.epoch_ == epoch &&
        metrics.mode_ == portraitMode_ && metrics.scale_ == scale_ && metrics.dead_ == dead &&
        metrics.entity_.lock() == entity) {
        // Player::portrait normally synchronizes out-of-world armor before measuring.
        if (!dead) {
            if (auto result = player->get().refresh_humanoid(); !result)
                return result;
        }
        set_size(metrics.size_);
        entity_ = std::move(entity);
        return {};
    }

    if (auto result = set_entity(std::move(entity)); !result)
        return result;
    metrics.entity_ = entity_;
    metrics.generation_ = generation;
    metrics.epoch_ = epoch;
    metrics.mode_ = portraitMode_;
    metrics.scale_ = scale_;
    metrics.dead_ = dead;
    metrics.size_ = size();
    return {};
}

void PortraitWidget::clear_preview() noexcept {
    entity_.reset();
}

std::expected<void, StarException> PortraitWidget::set_mode(PortraitMode mode) {
    portraitMode_ = mode;
    return update_size_(entity_);
}

std::expected<void, StarException> PortraitWidget::set_scale(float scale) {
    scale_ = scale;
    return update_size_(entity_);
}

std::expected<void, StarException> PortraitWidget::set_icon_mode() {
    iconMode_ = true;
    return update_size_(entity_);
}

void PortraitWidget::set_render_humanoid(bool renderHumanoid) {
    renderHumanoid_ = renderHumanoid;
}

std::expected<bool, StarException> PortraitWidget::send_event(InputEvent const&) {
    return false;
}

std::expected<void, StarException>
PortraitWidget::update_size_(std::shared_ptr<PortraitEntity> const& entity) {
    auto metadata = context().root().image_metadata_database();
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    if (!iconMode_ && entity) {
        auto portrait = entity->portrait(portraitMode_);
        if (!portrait)
            return std::unexpected(std::move(portrait.error()));
        auto bounds = Drawable::bound_box_all(**metadata, *portrait, false);
        if (!bounds)
            return std::unexpected(std::move(bounds.error()));
        set_size(bounds->is_null() ? Vec2I{} : Vec2I((bounds->size() * TILE_PIXELS * scale_).ceil()));
    } else {
        auto const& image =
            iconMode_ || portraitMode_ == PortraitMode::Bust || portraitMode_ == PortraitMode::Head
                ? iconImage_
                : noEntityImageFull_;
        auto imageSize = (*metadata)->image_size(image);
        if (!imageSize)
            return std::unexpected(std::move(imageSize.error()));
        set_size(Vec2I(*imageSize * scale_));
    }
    return {};
}

}  // namespace Star
