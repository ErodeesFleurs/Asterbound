import std;
import star.json;
import star.json_codec;
import star.json_extra;
import star.vector;
import star.rect;
import star.input_event;
import star.color;
import star.list;
import star.string;
import star.string_view;
import star.assets;
import star.content_runtime;
import star.humanoid;
import star.portrait_entity;
import star.player_types;
import star.player;
import star.anchor_types;
import star.asset_texture_group;
import star.gui_types;
import star.gui_context;
import star.widget;
import star.button_widget;
import star.portrait_widget;
import star.label_widget;
import star.large_char_plate_widget;

import star.format;
namespace Star {

LargeCharPlateWidget::LargeCharPlateWidget(ConstructionKey, GuiContext& context)
    : ButtonWidget(context) {}

namespace {
auto offset_field(Json const& config, String const& key) {
    return json_detail::require_field(config, key).and_then([](auto field) {
        return json_decode<Vec2I>(field.get());
    });
}

unsigned mode_index(std::shared_ptr<Player> const& player) {
    return player ? 1u + static_cast<unsigned>(player->mode_type()) : 0u;
}
}  // namespace

std::expected<std::shared_ptr<LargeCharPlateWidget>, StarException>
LargeCharPlateWidget::create(GuiContext& context, WidgetCallbackFunc mainCallback,
                             std::shared_ptr<Player> player) {
    auto widget = std::make_shared<LargeCharPlateWidget>(ConstructionKey{}, context);
    auto base = widget->initialize();
    if (!base)
        return std::unexpected(std::move(base.error()));
    auto assets = context.content().get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/interface.config:largeCharPlate");
    if (!config)
        return std::unexpected(std::move(config.error()));
    widget->config_ = *config;
    widget->set_callback(std::move(mainCallback));
    for (auto [key, target] :
         {std::pair{"backingImage", &LargeCharPlateWidget::playerPlate_},
          std::pair{"playerHover", &LargeCharPlateWidget::playerPlateHover_},
          std::pair{"noPlayer", &LargeCharPlateWidget::noPlayerPlate_},
          std::pair{"noPlayerHover", &LargeCharPlateWidget::noPlayerPlateHover_}}) {
        auto image = config->get<String>(String(std::string_view(key)));
        if (!image)
            return std::unexpected(std::move(image.error()));
        (*widget).*target = std::move(*image);
    }
    auto portraitOffset = offset_field(*config, "portraitOffset");
    if (!portraitOffset)
        return std::unexpected(std::move(portraitOffset.error()));
    widget->portraitOffset_ = *portraitOffset;
    auto scale = config->get<float>("portraitScale");
    if (!scale)
        return std::unexpected(std::move(scale.error()));
    auto portrait = PortraitWidget::create(context, {}, {.scale = *scale, .renderHumanoid = true});
    if (!portrait)
        return std::unexpected(std::move(portrait.error()));
    widget->portrait_ = std::move(*portrait);
    widget->portrait_->set_position(*portraitOffset);
    auto portraitChild = widget->add_child("portrait", widget->portrait_);
    if (!portraitChild)
        return std::unexpected(std::move(portraitChild.error()));

    auto createText = config->get<String>("noPlayerText");
    if (!createText)
        return std::unexpected(std::move(createText.error()));
    widget->createCharText_ = std::move(*createText);
    for (auto [key, target] :
         {std::pair{"textColor", &LargeCharPlateWidget::regularTextColor_},
          std::pair{"textColorDisabled", &LargeCharPlateWidget::disabledTextColor_},
          std::pair{"noPlayerTextColor", &LargeCharPlateWidget::createCharTextColor_}}) {
        auto color = json_detail::require_field(*config, String(std::string_view(key)))
                         .and_then([](auto field) { return json_decode<Vec3B>(field.get()); });
        if (!color)
            return std::unexpected(std::move(color.error()));
        (*widget).*target = Color::rgb(*color);
    }

    auto makeLabel =
        [&](String const& childName, String text, String const& offsetKey, String const& hKey,
            HorizontalAnchor hDefault, String const& vKey,
            Vec2I& offset) -> std::expected<std::shared_ptr<LabelWidget>, StarException> {
        auto parsedOffset = offset_field(*config, offsetKey);
        if (!parsedOffset)
            return std::unexpected(std::move(parsedOffset.error()));
        offset = *parsedOffset;
        auto anchors = text_anchors(*config, hKey, hDefault, vKey, VerticalAnchor::BottomAnchor);
        if (!anchors)
            return std::unexpected(std::move(anchors.error()));
        auto label = LabelWidget::create(context, std::move(text), Color::PALETTE_WHITE,
                                         anchors->first, anchors->second);
        if (!label)
            return std::unexpected(std::move(label.error()));
        (*label)->set_position(offset);
        auto child = widget->add_child(childName, *label);
        if (!child)
            return std::unexpected(std::move(child.error()));
        return std::move(*label);
    };
    auto modeText = config->get<String>("modeText");
    if (!modeText)
        return std::unexpected(std::move(modeText.error()));
    auto modeName =
        makeLabel("modeName", std::move(*modeText), "modeNameOffset", "modeNameHAnchor",
                  HorizontalAnchor::HMidAnchor, "modeNameVAnchor", widget->modeNameOffset_);
    if (!modeName)
        return std::unexpected(std::move(modeName.error()));
    widget->modeName_ = std::move(*modeName);
    auto mode = makeLabel("mode", {}, "modeOffset", "modeHAnchor", HorizontalAnchor::LeftAnchor,
                          "modeVAnchor", widget->modeOffset_);
    if (!mode)
        return std::unexpected(std::move(mode.error()));
    widget->mode_ = std::move(*mode);
    auto name =
        makeLabel("player", {}, "playerNameOffset", "playerNameHAnchor",
                  HorizontalAnchor::HMidAnchor, "playerNameVAnchor", widget->playerNameOffset_);
    if (!name)
        return std::unexpected(std::move(name.error()));
    widget->playerName_ = std::move(*name);
    if (auto bound = widget->set_player(std::move(player)); !bound)
        return std::unexpected(std::move(bound.error()));
    return widget;
}

std::expected<bool, StarException> LargeCharPlateWidget::setup_draw_region(RectI const& region) {
    // A failed binding may have left the previous slot's bounds. Retry before clipping.
    if (!bound_) {
        if (auto bound = set_player(player_); !bound)
            return std::unexpected(std::move(bound.error()));
    }
    return ButtonWidget::setup_draw_region(region);
}

std::expected<void, StarException> LargeCharPlateWidget::refresh_name_() {
    return playerName_->set_text(player_ ? player_->identity().name : createCharText_);
}

std::expected<void, StarException> LargeCharPlateWidget::render_impl() {
    Vec2I pressedOffset = is_pressed() ? ButtonWidget::pressed_offset() : Vec2I(0, 0);

    portrait_->set_position_if_changed(portraitOffset_ + pressedOffset);
    mode_->set_position_if_changed(modeOffset_ + pressedOffset);
    modeName_->set_position_if_changed(modeNameOffset_ + pressedOffset);
    playerName_->set_position_if_changed(playerNameOffset_ + pressedOffset);
    if (delete_)
        delete_->set_position_if_changed(deleteOffset_ + pressedOffset);

    if (auto rendered = ButtonWidget::render_impl(); !rendered || !render_active_())
        return rendered;
    auto index = mode_index(player_);
    if (index != displayedMode_ || (image_revision() && image_revision() != resourceRevision_)) {
        if (auto result = refresh_mode_(index); !result)
            return result;
    }
    return refresh_name_();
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
    PortraitWidget::Metrics metrics;
    return set_preview(std::move(player), metrics);
}

void LargeCharPlateWidget::clear_preview() noexcept {
    bound_ = false;
    player_.reset();
    portrait_->clear_preview();
}

std::expected<void, StarException>
LargeCharPlateWidget::set_preview(std::shared_ptr<Player> player,
                                  PortraitWidget::Metrics& metrics) {
    bool changeBackground = !bound_ || bool(player_) != bool(player);
    bool initialEmpty = !bound_ && !player_ && !player && !displayedMode_;
    bound_ = false;
    player_ = std::move(player);
    // A pending binding cannot animate or accept clicks. Retry it before clipping.
    if (auto result = refresh_mode_(mode_index(player_)); !result)
        return result;
    if (changeBackground) {
        auto images = player_ ? set_images(playerPlate_, playerPlateHover_)
                              : set_images(noPlayerPlate_, noPlayerPlateHover_);
        if (!images)
            return images;
    }
    if (!initialEmpty) {
        if (auto portrait = portrait_->set_preview(player_, metrics); !portrait)
            return portrait;
    }
    if (auto refreshed = refresh_name_(); !refreshed)
        return refreshed;
    modeName_->set_color(player_ ? regularTextColor_ : disabledTextColor_);
    playerName_->set_color(player_ ? regularTextColor_ : createCharTextColor_);
    if (!player_)
        enable();
    bound_ = true;
    return {};
}

std::expected<void, StarException> LargeCharPlateWidget::refresh_mode_(unsigned index) {
    auto textures = context().asset_texture_group();
    if (!textures)
        return std::unexpected(std::move(textures.error()));
    auto revision = textures->get().revision();
    if (resourceRevision_ != revision) {
        modes_ = {};
        displayedMode_.reset();
        trash_.reset();
        resourceRevision_ = revision;
    }
    if (index >= modes_.size())
        return std::unexpected(GuiException("Invalid character mode"));
    auto& mode = modes_[index];
    if (!mode) {
        auto assets = context().content().get<Assets>();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto table = (*assets)->json("/interface.config:modeTypeTextAndColor");
        if (!table)
            return std::unexpected(std::move(table.error()));
        auto row = table->array_ref()
                       .and_then([index](auto rows) { return rows.get().at(index); })
                       .and_then([](auto value) { return value.get().array_ref(); });
        if (!row)
            return std::unexpected(std::move(row.error()));
        auto text =
            row->get().at(0).and_then([](auto value) { return value.get().template as<String>(); });
        if (!text)
            return std::unexpected(std::move(text.error()));
        auto color =
            row->get().at(1).and_then([](auto value) { return json_decode<Vec3B>(value.get()); });
        if (!color)
            return std::unexpected(std::move(color.error()));
        mode.emplace(Mode{std::move(*text), Color::rgb(*color)});
    }
    if (auto result = mode_->set_text(mode->text); !result)
        return result;
    mode_->set_color(mode->color);
    displayedMode_ = index;
    return {};
}

std::expected<void, StarException> LargeCharPlateWidget::load_trash_() {
    auto config = config_.get("trashButton");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto trash = std::make_unique<Trash>();
    for (auto [key, target] :
         {std::pair{"baseImage", &Images::base}, std::pair{"hoverImage", &Images::hover},
          std::pair{"pressedImage", &Images::pressed},
          std::pair{"disabledImage", &Images::disabled}}) {
        auto image = config->get<String>(String(std::string_view(key)));
        if (!image)
            return std::unexpected(std::move(image.error()));
        trash->images.*target = std::move(*image);
    }
    auto offset = offset_field(*config, "offset");
    if (!offset)
        return std::unexpected(std::move(offset.error()));
    trash->offset = *offset;
    trash_ = std::move(trash);
    return {};
}

std::expected<void, StarException>
LargeCharPlateWidget::enable_delete(WidgetCallbackFunc callback) {
    if (!trash_) {
        if (auto loaded = load_trash_(); !loaded)
            return loaded;
    }
    auto button = ButtonWidget::create(context(), trash_->defaults);
    if (!button)
        return std::unexpected(std::move(button.error()));
    if (auto images = (*button)->set_images(trash_->images, {}, trash_->defaults); !images)
        return images;
    (*button)->set_callback(std::move(callback));
    (*button)->set_position(trash_->offset);
    disable_delete();
    if (auto child = add_child("trashButton", *button); !child)
        return child;
    delete_ = std::move(*button);
    deleteOffset_ = trash_->offset;
    return {};
}

void LargeCharPlateWidget::disable_delete() {
    if (delete_) {
        remove_child(*delete_);
        delete_.reset();
    }
}

std::expected<void, StarException> LargeCharPlateWidget::mouse_return_still_down() {
    // Pane sees the plate first. Defer the press until its children have declined it.
    return mouse_over();
}

std::expected<bool, StarException> LargeCharPlateWidget::send_event(InputEvent const& event) {
    if (!visibility() || !bound_)
        return false;
    bool releasingDelete = delete_ && delete_->is_pressed() &&
                           std::holds_alternative<MouseButtonUpEvent>(event) &&
                           std::get<MouseButtonUpEvent>(event).mouseButton == MouseButton::Left;
    if (delete_ && (std::holds_alternative<MouseMoveEvent>(event) || releasingDelete)) {
        auto const mouse = widgetContext.mouse_position(event);
        if (!mouse)
            return false;
        bool inside = delete_->in_member(*mouse);
        if (inside != delete_->is_hovered() || (!inside && delete_->is_pressed())) {
            auto result = inside ? delete_->mouse_over() : delete_->mouse_out();
            if (!result)
                return std::unexpected(std::move(result.error()));
        }
    }
    auto handled = Widget::send_event(event);
    if (!handled || *handled)
        return handled;
    if (releasingDelete)
        return true;
    return ButtonWidget::send_event(event);
}

std::expected<void, StarException> LargeCharPlateWidget::update(float dt) {
    if (auto updated = ButtonWidget::update(dt); !updated)
        return updated;
    if (!player_ || !bound_)
        return {};
    if (!animatePortrait_) {
        auto animate = config_.get<bool>("animatePortrait", true);
        if (!animate)
            return std::unexpected(std::move(animate.error()));
        animatePortrait_ = *animate;
    }
    if (!*animatePortrait_)
        return {};
    auto humanoid = player_->humanoid();
    bool deleting = delete_ && delete_->is_hovered();
    auto emote = deleting ? HumanoidEmote::Sad : HumanoidEmote::Idle;
    auto movement = deleting ? Humanoid::Run : is_hovered() ? Humanoid::Walk : Humanoid::Idle;
    if (auto result = humanoid->set_emote_state(emote); !result)
        return result;
    if (auto result = humanoid->set_state(movement); !result)
        return result;
    return humanoid->animate(dt, {});
}

}  // namespace Star
