import std;
import star.format;
import star.json;
import star.json_extra;
import star.vector;
import star.input_event;
import star.color;
import star.list;
import star.rect;
import star.logging;
import star.string;
import star.directives;
import star.text;
import star.random;
import star.assets;
import star.root;
import star.anchor_types;
import star.text_painter;
import star.gui_context;
import star.widget;
import star.button_group;
import star.button_widget;
import star.input;

namespace Star {

ButtonWidget::ButtonWidget(GuiContext& context) : Widget(context) {
    hovered = false;
    checkable = false;
    checked = false;
    disabled = false;
    highlighted = false;
    hasCheckedImages = false;
    sustain = false;
    invisible = false;
    hTextAnchor_ = HorizontalAnchor::HMidAnchor;
    fontColor_ = Color::PALETTE_WHITE;
    fontColorDisabled_ = Color::PALETTE_GRAY;
}

std::expected<std::shared_ptr<ButtonWidget>, StarException>
ButtonWidget::create(GuiContext& context) {
    Defaults defaults;
    return create(context, defaults);
}

std::expected<std::shared_ptr<ButtonWidget>, StarException>
ButtonWidget::create(GuiContext& context, Defaults& defaults) {
    auto button = std::shared_ptr<ButtonWidget>(new ButtonWidget(context));
    auto initialized = button->initialize_(defaults);
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return button;
}

std::expected<void, StarException> ButtonWidget::initialize() {
    Defaults defaults;
    return initialize_(defaults);
}

std::expected<void, StarException> ButtonWidget::initialize_(Defaults& defaults) {
    if (!defaults.sounds_) {
        if (auto loaded = defaults.load_(context()); !loaded)
            return loaded;
    }
    pressedOffset = defaults.pressedOffset_;
    textStyle = defaults.textStyle_;
    sounds_ = defaults.sounds_;
    return {};
}

std::expected<void, StarException> ButtonWidget::Defaults::load_(GuiContext& context) {
    auto assets = context.root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/interface.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto offsetJson = config->get("buttonPressedOffset");
    if (!offsetJson)
        return std::unexpected(std::move(offsetJson.error()));
    auto offset = json_to_vec2i(*offsetJson);
    if (!offset)
        return std::unexpected(std::move(offset.error()));
    pressedOffset_ = *offset;
    auto styleJson = config->get("buttonTextStyle");
    if (!styleJson)
        return std::unexpected(std::move(styleJson.error()));
    auto style = TextStyle::create(*styleJson);
    if (!style)
        return std::unexpected(std::move(style.error()));
    textStyle_ = std::move(*style);
    auto sounds = std::make_shared<Sounds>();
    for (auto [key, target] :
         {std::pair{"buttonClickSound", &Sounds::click},
          std::pair{"buttonReleaseSound", &Sounds::release},
          std::pair{"buttonHoverSound", &Sounds::hover},
          std::pair{"buttonHoverOffSound", &Sounds::hoverOff}}) {
        auto value = config->find(std::string_view(key));
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (!*value)
            continue;
        auto list = json_to_string_list((*value)->get());
        if (!list) {
            auto logged = context.root().logger().warn("Ignoring malformed {}: {}", key,
                                                       list.error().what());
            if (!logged)
                return logged;
            continue;
        }
        (*sounds).*target = std::move(*list);
    }
    sounds_ = std::move(sounds);
    return {};
}

std::expected<std::shared_ptr<ButtonWidget>, StarException>
ButtonWidget::create(GuiContext& context, WidgetCallbackFunc callback, String const& baseImage,
                     String const& hoverImage, String const& pressedImage,
                     String const& disabledImage) {
    auto button = create(context);
    if (!button)
        return std::unexpected(std::move(button.error()));
    (*button)->set_callback(std::move(callback));
    auto images = (*button)->set_images(baseImage, hoverImage, pressedImage, disabledImage);
    if (!images)
        return std::unexpected(std::move(images.error()));
    return button;
}

std::expected<void, StarException> ButtonWidget::render_impl() {
    std::shared_ptr<Widget> owner;
    if (is_pressed() && sustain_callback_on_down_hold() && callback_) {
        owner = weak_from_this().lock();
        if (auto called = invoke_callback_(); !called)
            return called;
    }

    bool const pressed = is_pressed();
    Vec2F position = Vec2F(screen_position());
    Vec2F textPosition = position + Vec2F(textOffset);
    if (hTextAnchor_ == HorizontalAnchor::HMidAnchor)
        textPosition += Vec2F(size()) / 2;
    else if (hTextAnchor_ == HorizontalAnchor::RightAnchor)
        textPosition += Vec2F(size()[0], size()[1] / 2);
    else if (hTextAnchor_ == HorizontalAnchor::LeftAnchor)
        textPosition += Vec2F(0, size()[1] / 2);
    // We need to show the down button offset if we're pressing the button or
    // don't have checked images and thus need some way to show that the button
    // is checked (there's probably some better default behavior in that case)
    if (pressed || (checked && !hasCheckedImages)) {
        position += Vec2F(pressedOffset);
        textPosition += Vec2F(pressedOffset);
    }

    bool const selected = hasCheckedImages && checked;
    auto const& images = selected ? checkedImages_ : images_;
    std::optional<std::reference_wrapper<String const>> image;
    if (disabled)
        image = std::cref(images.disabled);
    else if ((pressed || highlighted) && !images.pressed.empty())
        image = std::cref(images.pressed);
    else if ((pressed || hovered || highlighted) && !images.hover.empty())
        image = std::cref(images.hover);
    else if (selected || !invisible)
        image = std::cref(images.base);
    if (image) {
        auto drawn = draw_button_part(image->get(), position);
        if (!drawn)
            return std::unexpected(std::move(drawn.error()));
    }
    if (!overlayImage.empty()) {
        auto drawn = draw_button_part(overlayImage, position);
        if (!drawn)
            return std::unexpected(std::move(drawn.error()));
    }
    if (!text.empty()) {
        auto& gui = context();
        auto style = gui.set_text_style(textStyle);
        if (!style)
            return std::unexpected(std::move(style.error()));
        auto color = gui.set_font_color((disabled                       ? fontColorDisabled_
                                         : fontColorChecked_ && checked ? *fontColorChecked_
                                                                        : fontColor_)
                                            .to_rgba());
        if (!color)
            return std::unexpected(std::move(color.error()));
        auto rendered = gui.render_interface_text(text, {textPosition, hTextAnchor_,
                                                         VerticalAnchor::VMidAnchor});
        auto cleared = gui.clear_text_style();
        if (!rendered)
            return std::unexpected(std::move(rendered.error()));
        if (!cleared)
            return std::unexpected(std::move(cleared.error()));
    }
    return {};
}

static std::expected<void, StarException> play_button_sound(GuiContext& gui,
                                                            StringList const& sounds) {
    if (sounds.empty())
        return {};
    auto sound = gui.root().random().sample_ref(sounds);
    if (!sound)
        return std::unexpected(std::move(sound.error()));
    if (sound->get().empty())
        return {};
    return gui.play_optional_audio(sound->get());
}

std::expected<bool, StarException> ButtonWidget::send_event(InputEvent const& event) {
    if (visible && !disabled) {
        if (std::holds_alternative<MouseButtonDownEvent>(event) &&
            std::get<MouseButtonDownEvent>(event).mouseButton == MouseButton::Left) {
            if (in_member(*context().mouse_position(event))) {
                if (!is_pressed()) {
                    if (auto played = play_button_sound(context(), sounds_->click); !played)
                        return std::unexpected(std::move(played.error()));
                }
                auto pressed = set_pressed(true);
                if (!pressed)
                    return std::unexpected(std::move(pressed.error()));
                if (callback_) {
                    auto focused = focus();
                    if (!focused)
                        return std::unexpected(std::move(focused.error()));
                    return true;
                }
            } else {
                auto blurred = blur();
                if (!blurred)
                    return std::unexpected(std::move(blurred.error()));
                return false;
            }
        } else if (auto up = std::get_if<MouseButtonUpEvent>(&event);
                   up && up->mouseButton == MouseButton::Left) {
            if (pressState_ == PressState::Pressed) {
                if (auto played = play_button_sound(context(), sounds_->release); !played) {
                    pressState_ = PressState::Released;
                    return std::unexpected(std::move(played.error()));
                }
            }
            auto pressed = set_pressed(false);
            if (!pressed)
                return std::unexpected(std::move(pressed.error()));
            return false;
        }
    }

    return false;
}

std::expected<void, StarException> ButtonWidget::cancel_pointer_input() {
    hovered = false;
    pressState_ = PressState::Released;
    return Widget::cancel_pointer_input();
}

std::expected<void, StarException> ButtonWidget::mouse_over() {
    auto over = Widget::mouse_over();
    if (!over)
        return std::unexpected(std::move(over.error()));
    if (!disabled) {
        if (!hovered) {
            if (auto played = play_button_sound(context(), sounds_->hover); !played)
                return played;
        }
        hovered = true;
    }
    return {};
}

std::expected<void, StarException> ButtonWidget::mouse_out() {
    auto out = Widget::mouse_out();
    if (!out)
        return std::unexpected(std::move(out.error()));
    if (!disabled && hovered) {
        if (auto played = play_button_sound(context(), sounds_->hoverOff); !played)
            return played;
    }
    hovered = false;
    pressState_ = PressState::Released;
    return {};
}

std::expected<void, StarException> ButtonWidget::mouse_return_still_down() {
    auto returned = Widget::mouse_return_still_down();
    if (!returned)
        return std::unexpected(std::move(returned.error()));
    if (!is_pressed()) {
        if (auto played = play_button_sound(context(), sounds_->click); !played)
            return played;
    }
    hovered = true;
    pressState_ = PressState::Pressed;
    return {};
}

std::expected<void, StarException> ButtonWidget::hide() {
    auto hidden = Widget::hide();
    if (!hidden)
        return std::unexpected(std::move(hidden.error()));
    pressState_ = PressState::Released;
    hovered = false;
    return {};
}

void ButtonWidget::set_callback(WidgetCallbackFunc newCallback) {
    callback_ = newCallback ? std::make_shared<WidgetCallbackFunc>(std::move(newCallback)) : nullptr;
}

std::expected<void, StarException> ButtonWidget::invoke_callback_() {
    auto input = context().input();
    if (!input)
        return std::unexpected(std::move(input.error()));
    auto unlocker = input->get().unlock_clipboard();
    auto callback = callback_;
    return (*callback)(*this);
}

std::shared_ptr<ButtonGroup> ButtonWidget::button_group() const {
    return buttonGroup_.lock();
}

std::expected<void, StarException>
ButtonWidget::set_button_group(std::shared_ptr<ButtonGroup> newGroup, int id) {
    auto oldGroup = button_group();
    if (oldGroup && oldGroup == newGroup)
        return {};

    if (newGroup) {
        auto assigned = newGroup->register_button_(*this, id);
        if (!assigned)
            return std::unexpected(std::move(assigned.error()));
        id = *assigned;
    }
    if (oldGroup)
        oldGroup->unregister_button_(*this);
    buttonGroup_ = newGroup;
    buttonGroupId_ = newGroup ? id : ButtonGroup::NO_BUTTON;
    if (newGroup)
        set_checkable(true);
    return {};
}

int ButtonWidget::button_group_id() const {
    return buttonGroup_.expired() ? ButtonGroup::NO_BUTTON : buttonGroupId_;
}

bool ButtonWidget::is_hovered() const {
    return hovered;
}

bool ButtonWidget::is_pressed() const {
    return pressState_ != PressState::Released;
}

std::expected<void, StarException> ButtonWidget::set_pressed(bool shouldBePressed) {
    if (shouldBePressed) {
        pressState_ = PressState::Pressed;
        return {};
    }
    if (pressState_ != PressState::Pressed)
        return {};

    // Callbacks still observe a pressed button, but cannot release this press twice.
    // A nested press or cancellation supersedes the release being dispatched.
    auto owner = weak_from_this().lock();
    pressState_ = PressState::Releasing;
    auto result = check();
    if (result && callback_)
        result = invoke_callback_();
    if (pressState_ == PressState::Releasing)
        pressState_ = PressState::Released;
    return result;
}

bool ButtonWidget::is_checkable() const {
    return checkable;
}

void ButtonWidget::set_checkable(bool allowChecking) {
    checkable = allowChecking;
}

bool ButtonWidget::is_highlighted() const {
    return highlighted;
}

void ButtonWidget::set_highlighted(bool shouldHighlight) {
    highlighted = shouldHighlight;
}

bool ButtonWidget::is_checked() const {
    return checked;
}

void ButtonWidget::set_checked(bool shouldBeChecked) {
    if (checked == shouldBeChecked)
        return;
    checked = shouldBeChecked;
    if (auto group = button_group())
        group->invalidate_selection_();
}

std::expected<void, StarException> ButtonWidget::check() {
    if (!checkable)
        return {};
    if (auto group = button_group()) {
        if (group->toggle() || !checked)
            return group->check_(std::static_pointer_cast<ButtonWidget>(shared_from_this()));
    } else {
        checked = !checked;
    }
    return {};
}

bool ButtonWidget::sustain_callback_on_down_hold() {
    return sustain;
}

void ButtonWidget::set_sustain_callback_on_down_hold(bool keepCalling) {
    sustain = keepCalling;
}

static std::expected<void, StarException> resolve_disabled_image(GuiContext& context,
                                                                ButtonWidget::Images& images,
                                                                std::optional<String>& suffix) {
    if (images.base.empty() || !images.disabled.empty())
        return {};
    if (!suffix) {
        auto assets = context.root().assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto json = (*assets)->json("/interface.config:disabledButton");
        if (!json)
            return std::unexpected(std::move(json.error()));
        auto value = json->to_string();
        if (!value)
            return std::unexpected(std::move(value.error()));
        suffix = std::move(*value);
    }
    images.disabled = images.base + *suffix;
    return {};
}

std::expected<void, StarException>
ButtonWidget::set_images(Images normal, Images selected, Defaults& defaults) {
    for (auto images : {std::ref(normal), std::ref(selected)}) {
        if (auto resolved = resolve_disabled_image(context(), images, defaults.disabledSuffix_);
            !resolved)
            return resolved;
    }
    if (auto sized = update_size_(normal, selected); !sized)
        return sized;
    images_ = std::move(normal);
    checkedImages_ = std::move(selected);
    hasCheckedImages = !checkedImages_.base.empty();
    return {};
}

std::expected<void, StarException> ButtonWidget::set_images(String const& base, String const& hover,
                                                            String const& pressed,
                                                            String const& disabled) {
    Images normal{base, hover, pressed, disabled};
    std::optional<String> suffix;
    if (auto resolved = resolve_disabled_image(context(), normal, suffix); !resolved)
        return resolved;
    if (auto sized = update_size_(normal, checkedImages_); !sized)
        return sized;
    images_ = std::move(normal);
    return {};
}

std::expected<void, StarException>
ButtonWidget::set_checked_images(String const& base, String const& hover, String const& pressed,
                                  String const& disabled) {
    Images selected{base, hover, pressed, disabled};
    std::optional<String> suffix;
    if (auto resolved = resolve_disabled_image(context(), selected, suffix); !resolved)
        return resolved;
    if (auto sized = update_size_(images_, selected); !sized)
        return sized;
    checkedImages_ = std::move(selected);
    hasCheckedImages = !checkedImages_.base.empty();
    return {};
}

void ButtonWidget::set_overlay_image(String const& newOverlayImage) {
    overlayImage = newOverlayImage;
}

Vec2I const& ButtonWidget::pressed_offset() const {
    return pressedOffset;
}

void ButtonWidget::set_pressed_offset(Vec2I const& offset) {
    pressedOffset = offset;
}

String const& ButtonWidget::get_text() const {
    return text;
}

void ButtonWidget::set_text(String const& newText) {
    text = newText;
}

void ButtonWidget::set_font_size(int size) {
    textStyle.fontSize = size;
}

void ButtonWidget::set_font_directives(String directives) {
    textStyle.directives = directives;
}

void ButtonWidget::set_text_offset(Vec2I offset) {
    textOffset = offset;
}

void ButtonWidget::set_text_align(HorizontalAnchor hAnchor) {
    hTextAnchor_ = hAnchor;
}

void ButtonWidget::set_font_color(Color color) {
    textStyle.color = (fontColor_ = color).to_rgba();
}

void ButtonWidget::set_font_color_disabled(Color color) {
    fontColorDisabled_ = color;
}

void ButtonWidget::set_font_color_checked(Color color) {
    fontColorChecked_ = color;
}

// Although ButtonWidget wraps other widgets from time to time.  These should never be "accessible"
std::shared_ptr<Widget> ButtonWidget::get_child_at(Vec2I const&) {
    return {};
}

void ButtonWidget::disable() {
    disabled = true;
    pressState_ = PressState::Released;
}

void ButtonWidget::enable() {
    disabled = false;
}

void ButtonWidget::set_enabled(bool enabled) {
    disabled = !enabled;
    if (!enabled)
        pressState_ = PressState::Released;
}

void ButtonWidget::set_invisible(bool makeInvisible) {
    invisible = makeInvisible;
}

RectI ButtonWidget::get_scissor_rect() const {
    if (is_pressed() || (checked && !hasCheckedImages)) {
        return RectI::with_size(screen_position() + pressedOffset, size());
    }
    return RectI::with_size(screen_position(), size());
}

std::expected<void, StarException> ButtonWidget::draw_button_part(String const& image,
                                                                  Vec2F const& position) {
    auto imageSize = context().texture_size(image);
    if (!imageSize)
        return std::unexpected(std::move(imageSize.error()));
    auto offset = (Vec2F(buttonBoundSize) - Vec2F(*imageSize)) / 2;
    return context().draw_interface_quad(image, position + offset);
}

std::expected<void, StarException>
ButtonWidget::update_size_(Images const& normal, Images const& selected) {
    if (invisible || normal.base.empty())
        return {};
    Vec2U bounds{};
    for (auto state : {std::cref(normal), std::cref(selected)}) {
        auto const& images = state.get();
        for (auto image : {std::cref(images.base), std::cref(images.hover),
                           std::cref(images.pressed), std::cref(images.disabled)}) {
            if (image.get().empty())
                continue;
            auto imageSize = context().texture_size(image.get());
            if (!imageSize)
                return std::unexpected(std::move(imageSize.error()));
            bounds = bounds.piecewise_max(*imageSize);
        }
    }
    buttonBoundSize = bounds;
    set_size(Vec2I(bounds));
    return {};
}

}  // namespace Star
