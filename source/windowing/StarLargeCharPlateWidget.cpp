import std;
import star.json;
import star.json_extra;
import star.vector;
import star.casting;
import star.input_event;
import star.color;
import star.font;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.bi_map;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.string;
import star.text;
import star.asset_path;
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
import star.button_group;
import star.button_widget;
import star.portrait_widget;
import star.label_widget;
import star.large_char_plate_widget;

import star.format;
namespace Star {

LargeCharPlateWidget::LargeCharPlateWidget(GuiContext& context)
    : ButtonWidget(context),
      portraitScale_(0) {}

std::expected<std::shared_ptr<LargeCharPlateWidget>, StarException>
LargeCharPlateWidget::create(GuiContext& context, WidgetCallbackFunc mainCallback,
                             std::shared_ptr<Player> player) {
    auto widget = std::shared_ptr<LargeCharPlateWidget>(new LargeCharPlateWidget(context));
    auto base = widget->initialize();
    if (!base)
        return std::unexpected(std::move(base.error()));
    widget->player_ = std::move(player);
    widget->set_size(widget->ButtonWidget::size());
    auto assets = context.root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/interface.config:largeCharPlate");
    if (!config)
        return std::unexpected(std::move(config.error()));
    widget->config_ = *config;
    auto backing = config->get_string("backingImage");
    if (!backing)
        return std::unexpected(std::move(backing.error()));
    widget->set_callback(std::move(mainCallback));
    auto images = widget->set_images(*backing);
    if (!images)
        return std::unexpected(std::move(images.error()));
    widget->playerPlate_ = std::move(*backing);
    auto hover = config->get_string("playerHover");
    if (!hover)
        return std::unexpected(std::move(hover.error()));
    widget->playerPlateHover_ = std::move(*hover);
    auto noPlayer = config->get_string("noPlayer");
    if (!noPlayer)
        return std::unexpected(std::move(noPlayer.error()));
    widget->noPlayerPlate_ = std::move(*noPlayer);
    auto noHover = config->get_string("noPlayerHover");
    if (!noHover)
        return std::unexpected(std::move(noHover.error()));
    widget->noPlayerPlateHover_ = std::move(*noHover);
    auto portraitOffsetJson = config->get("portraitOffset");
    if (!portraitOffsetJson)
        return std::unexpected(std::move(portraitOffsetJson.error()));
    auto portraitOffset = json_to_vec2i(*portraitOffsetJson);
    if (!portraitOffset)
        return std::unexpected(std::move(portraitOffset.error()));
    widget->portraitOffset_ = *portraitOffset;
    auto scale = config->get_float("portraitScale");
    if (!scale)
        return std::unexpected(std::move(scale.error()));
    widget->portraitScale_ = *scale;
    auto portrait = PortraitWidget::create(context);
    if (!portrait)
        return std::unexpected(std::move(portrait.error()));
    widget->portrait_ = *portrait;
    auto scaled = (*portrait)->set_scale(*scale);
    if (!scaled)
        return std::unexpected(std::move(scaled.error()));
    (*portrait)->set_position(*portraitOffset);
    (*portrait)->set_render_humanoid(true);
    auto portraitChild = widget->add_child("portrait", *portrait);
    if (!portraitChild)
        return std::unexpected(std::move(portraitChild.error()));

    auto regularJson = config->get("textColor");
    if (!regularJson)
        return std::unexpected(std::move(regularJson.error()));
    auto regular = json_to_vec3b(*regularJson);
    if (!regular)
        return std::unexpected(std::move(regular.error()));
    widget->regularTextColor_ = Color::rgb(*regular);
    auto disabledJson = config->get("textColorDisabled");
    if (!disabledJson)
        return std::unexpected(std::move(disabledJson.error()));
    auto disabled = json_to_vec3b(*disabledJson);
    if (!disabled)
        return std::unexpected(std::move(disabled.error()));
    widget->disabledTextColor_ = Color::rgb(*disabled);
    auto createText = config->get_string("noPlayerText");
    if (!createText)
        return std::unexpected(std::move(createText.error()));
    widget->createCharText_ = std::move(*createText);
    auto createColorJson = config->get("noPlayerTextColor");
    if (!createColorJson)
        return std::unexpected(std::move(createColorJson.error()));
    auto createColor = json_to_vec3b(*createColorJson);
    if (!createColor)
        return std::unexpected(std::move(createColor.error()));
    widget->createCharTextColor_ = Color::rgb(*createColor);

    if (!HORIZONTAL_ANCHOR_NAMES)
        return std::unexpected(HORIZONTAL_ANCHOR_NAMES.error());
    if (!VERTICAL_ANCHOR_NAMES)
        return std::unexpected(VERTICAL_ANCHOR_NAMES.error());
    auto makeLabel =
        [&](String const& childName, String text, String const& offsetKey, String const& hKey,
            String const& hDefault, String const& vKey,
            Vec2I& offset) -> std::expected<std::shared_ptr<LabelWidget>, StarException> {
        auto offsetJson = config->get(offsetKey);
        if (!offsetJson)
            return std::unexpected(std::move(offsetJson.error()));
        auto parsedOffset = json_to_vec2i(*offsetJson);
        if (!parsedOffset)
            return std::unexpected(std::move(parsedOffset.error()));
        offset = *parsedOffset;
        auto hName = config->get_string(hKey, hDefault);
        if (!hName)
            return std::unexpected(std::move(hName.error()));
        auto h = HORIZONTAL_ANCHOR_NAMES->get_left(*hName);
        if (!h)
            return std::unexpected(std::move(h.error()));
        auto vName = config->get_string(vKey, "bottom");
        if (!vName)
            return std::unexpected(std::move(vName.error()));
        auto v = VERTICAL_ANCHOR_NAMES->get_left(*vName);
        if (!v)
            return std::unexpected(std::move(v.error()));
        auto label =
            LabelWidget::create(context, std::move(text), Color::PALETTE_WHITE, h->get(), v->get());
        if (!label)
            return std::unexpected(std::move(label.error()));
        (*label)->set_position(offset);
        auto child = widget->add_child(childName, *label);
        if (!child)
            return std::unexpected(std::move(child.error()));
        return *label;
    };
    auto modeText = config->get_string("modeText");
    if (!modeText)
        return std::unexpected(std::move(modeText.error()));
    auto modeName = makeLabel("modeName", std::move(*modeText), "modeNameOffset", "modeNameHAnchor",
                              "mid", "modeNameVAnchor", widget->modeNameOffset_);
    if (!modeName)
        return std::unexpected(std::move(modeName.error()));
    widget->modeName_ = *modeName;
    auto mode = makeLabel("mode", {}, "modeOffset", "modeHAnchor", "left", "modeVAnchor",
                          widget->modeOffset_);
    if (!mode)
        return std::unexpected(std::move(mode.error()));
    widget->mode_ = *mode;
    auto name = makeLabel("player", {}, "playerNameOffset", "playerNameHAnchor", "mid",
                          "playerNameVAnchor", widget->playerNameOffset_);
    if (!name)
        return std::unexpected(std::move(name.error()));
    widget->playerName_ = *name;
    (*name)->set_color(widget->createCharTextColor_);
    return widget;
}

std::expected<void, StarException> LargeCharPlateWidget::render_impl() {
    Vec2I pressedOffset = is_pressed() ? ButtonWidget::pressed_offset() : Vec2I(0, 0);

    portrait_->set_position(portraitOffset_ + pressedOffset);
    mode_->set_position(modeOffset_ + pressedOffset);
    modeName_->set_position(modeNameOffset_ + pressedOffset);
    playerName_->set_position(playerNameOffset_ + pressedOffset);
    if (delete_) {
        delete_->set_position(deleteOffset_ + pressedOffset);
    }

    if (player_) {
        auto images = ButtonWidget::set_images(playerPlate_, playerPlateHover_);
        if (!images)
            return std::unexpected(std::move(images.error()));
        auto rendered = ButtonWidget::render_impl();
        if (!rendered)
            return std::unexpected(std::move(rendered.error()));
        modeName_->set_color(regularTextColor_);
        playerName_->set_color(regularTextColor_);
        auto name = player_->name();
        if (!name)
            return std::unexpected(std::move(name.error()));
        return playerName_->set_text(*name);
    } else {
        auto images = ButtonWidget::set_images(noPlayerPlate_, noPlayerPlateHover_);
        if (!images)
            return std::unexpected(std::move(images.error()));
        ButtonWidget::enable();
        auto rendered = ButtonWidget::render_impl();
        if (!rendered)
            return std::unexpected(std::move(rendered.error()));
        modeName_->set_color(disabledTextColor_);
        playerName_->set_color(createCharTextColor_);
        return playerName_->set_text(createCharText_);
    }
}

std::expected<void, StarException> LargeCharPlateWidget::mouse_out() {
    if (delete_) {
        auto result = delete_->mouse_out();
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return ButtonWidget::mouse_out();
}

std::expected<void, StarException>
LargeCharPlateWidget::set_player(std::shared_ptr<Player> player) {
    player_ = std::move(player);
    auto portrait = portrait_->set_entity(player_);
    if (!portrait)
        return std::unexpected(std::move(portrait.error()));
    String name = createCharText_;
    if (player_) {
        auto playerName = player_->name();
        if (!playerName)
            return std::unexpected(std::move(playerName.error()));
        name = std::move(*playerName);
    }
    auto text = playerName_->set_text(std::move(name));
    if (!text)
        return std::unexpected(std::move(text.error()));
    auto assets = context().root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto modesJson = (*assets)->json("/interface.config:modeTypeTextAndColor");
    if (!modesJson)
        return std::unexpected(std::move(modesJson.error()));
    auto modes = modesJson->to_array();
    if (!modes)
        return std::unexpected(std::move(modes.error()));
    auto modeJson = modes->at(player_ ? 1 + static_cast<int>(player_->mode_type()) : 0);
    if (!modeJson)
        return std::unexpected(std::move(modeJson.error()));
    auto mode = modeJson->get().to_array();
    if (!mode)
        return std::unexpected(std::move(mode.error()));
    auto modeTextJson = mode->at(0);
    if (!modeTextJson)
        return std::unexpected(std::move(modeTextJson.error()));
    auto modeText = modeTextJson->get().to_string();
    if (!modeText)
        return std::unexpected(std::move(modeText.error()));
    auto modeColorJson = mode->at(1);
    if (!modeColorJson)
        return std::unexpected(std::move(modeColorJson.error()));
    auto modeColor = json_to_vec3b(modeColorJson->get());
    if (!modeColor)
        return std::unexpected(std::move(modeColor.error()));
    auto result = mode_->set_text(*modeText);
    if (!result)
        return std::unexpected(std::move(result.error()));
    mode_->set_color(Color::rgb(*modeColor));
    return {};
}

std::expected<void, StarException>
LargeCharPlateWidget::enable_delete(WidgetCallbackFunc const& callback) {
    disable_delete();
    auto config = config_.get("trashButton");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto base = config->get_string("baseImage");
    if (!base)
        return std::unexpected(std::move(base.error()));
    auto hover = config->get_string("hoverImage");
    if (!hover)
        return std::unexpected(std::move(hover.error()));
    auto pressed = config->get_string("pressedImage");
    if (!pressed)
        return std::unexpected(std::move(pressed.error()));
    auto disabled = config->get_string("disabledImage");
    if (!disabled)
        return std::unexpected(std::move(disabled.error()));
    auto offsetJson = config->get("offset");
    if (!offsetJson)
        return std::unexpected(std::move(offsetJson.error()));
    auto offset = json_to_vec2i(*offsetJson);
    if (!offset)
        return std::unexpected(std::move(offset.error()));
    auto button = ButtonWidget::create(context(), callback, *base, *hover, *pressed, *disabled);
    if (!button)
        return std::unexpected(std::move(button.error()));
    auto child = add_child("trashButton", *button);
    if (!child)
        return std::unexpected(std::move(child.error()));
    delete_ = std::move(*button);
    delete_->set_position(*offset);
    deleteOffset_ = *offset;
    return {};
}

void LargeCharPlateWidget::disable_delete() {
    if (delete_) {
        remove_child(*delete_);
    }

    delete_ = {};
}

std::expected<bool, StarException> LargeCharPlateWidget::send_event(InputEvent const& event) {
    if (std::holds_alternative<MouseMoveEvent>(event) && delete_) {
        auto result = delete_->in_member(*widgetContext.mouse_position(event))
                          ? delete_->mouse_over()
                          : delete_->mouse_out();
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    auto handled = Widget::send_event(event);
    if (!handled)
        return std::unexpected(std::move(handled.error()));
    if (*handled)
        return true;
    return ButtonWidget::send_event(event);
}

std::expected<void, StarException> LargeCharPlateWidget::update(float dt) {
    auto result = ButtonWidget::update(dt);
    if (!result)
        return std::unexpected(std::move(result.error()));
    if (!player_)
        return {};
    auto animate = config_.get_bool("animatePortrait", true);
    if (!animate)
        return std::unexpected(std::move(animate.error()));
    if (!*animate)
        return {};
    auto humanoid = player_->humanoid();
    if (delete_ && delete_->is_hovered()) {
        result = humanoid->set_emote_state(HumanoidEmote::Sad);
        if (!result)
            return std::unexpected(std::move(result.error()));
        result = humanoid->set_state(Humanoid::Run);
        if (!result)
            return std::unexpected(std::move(result.error()));
    } else {
        result = humanoid->set_emote_state(HumanoidEmote::Idle);
        if (!result)
            return std::unexpected(std::move(result.error()));
        result = humanoid->set_state(is_hovered() ? Humanoid::Walk : Humanoid::Idle);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return humanoid->animate(dt, {});
}

}  // namespace Star
