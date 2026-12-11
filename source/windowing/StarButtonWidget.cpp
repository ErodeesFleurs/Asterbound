import std;
import star.format;
import star.json;
import star.json_extra;
import star.vector;
import star.casting;
import star.input_event;
import star.color;
import star.font;
import star.list;
import star.rect;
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
import star.random;

import star.application;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;
import star.image;
import star.application_controller;
import star.renderer;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.button_widget;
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
import star.input;

namespace Star {

ButtonWidget::ButtonWidget(GuiContext& context) : Widget(context) {
    hovered = false;
    pressed = false;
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
    auto button = std::shared_ptr<ButtonWidget>(new ButtonWidget(context));
    auto initialized = button->initialize();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return button;
}

std::expected<void, StarException> ButtonWidget::initialize() {
    auto assets = context().root().assets();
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
    pressedOffset = *offset;
    auto styleJson = config->get("buttonTextStyle");
    if (!styleJson)
        return std::unexpected(std::move(styleJson.error()));
    auto style = TextStyle::create(*styleJson);
    if (!style)
        return std::unexpected(std::move(style.error()));
    textStyle = std::move(*style);
    for (auto entry :
         {std::pair{std::string_view("buttonClickSound"), std::ref(clickSounds)},
          std::pair{std::string_view("buttonReleaseSound"), std::ref(releaseSounds)},
          std::pair{std::string_view("buttonHoverSound"), std::ref(hoverSounds)},
          std::pair{std::string_view("buttonHoverOffSound"), std::ref(hoverOffSounds)}}) {
        auto sounds = config->get(entry.first, JsonArray{}).and_then([](Json value) {
            return json_to_string_list(value);
        });
        if (!sounds) {
            auto logged = context().root().logger().warn("Ignoring malformed {}: {}", entry.first,
                                                         sounds.error().what());
            if (!logged)
                return logged;
            continue;
        }
        entry.second.get() = std::move(*sounds);
    }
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
    return *button;
}

std::expected<void, StarException> ButtonWidget::render_impl() {
    if (is_pressed() && sustain_callback_on_down_hold() && callback) {
        auto input = context().input();
        if (!input)
            return std::unexpected(std::move(input.error()));
        auto unlocker = input->get().unlock_clipboard();
        auto called = callback(*this);
        if (!called)
            return std::unexpected(std::move(called.error()));
    }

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

    std::optional<std::reference_wrapper<String const>> image;
    if (hasCheckedImages && checked) {
        if (disabled)
            image = std::cref(disabledImageChecked);
        else if ((pressed || highlighted) && !pressedImageChecked.empty())
            image = std::cref(pressedImageChecked);
        else if ((pressed || hovered || highlighted) && !hoverImageChecked.empty())
            image = std::cref(hoverImageChecked);
        else
            image = std::cref(baseImageChecked);
    } else {
        if (disabled)
            image = std::cref(disabledImage);
        else if ((pressed || highlighted) && !pressedImage.empty())
            image = std::cref(pressedImage);
        else if ((pressed || hovered || highlighted) && !hoverImage.empty())
            image = std::cref(hoverImage);
        else if (!invisible)
            image = std::cref(baseImage);
    }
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
                    if (auto played = play_button_sound(context(), clickSounds); !played)
                        return std::unexpected(std::move(played.error()));
                }
                auto pressed = set_pressed(true);
                if (!pressed)
                    return std::unexpected(std::move(pressed.error()));
                if (callback) {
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
            if (is_pressed()) {
                if (auto played = play_button_sound(context(), releaseSounds); !played)
                    return std::unexpected(std::move(played.error()));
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
    pressed = false;
    return Widget::cancel_pointer_input();
}

std::expected<void, StarException> ButtonWidget::mouse_over() {
    auto over = Widget::mouse_over();
    if (!over)
        return std::unexpected(std::move(over.error()));
    if (!disabled) {
        if (!hovered) {
            if (auto played = play_button_sound(context(), hoverSounds); !played)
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
        if (auto played = play_button_sound(context(), hoverOffSounds); !played)
            return played;
    }
    hovered = false;
    pressed = false;
    return {};
}

std::expected<void, StarException> ButtonWidget::mouse_return_still_down() {
    auto returned = Widget::mouse_return_still_down();
    if (!returned)
        return std::unexpected(std::move(returned.error()));
    if (!is_pressed()) {
        if (auto played = play_button_sound(context(), clickSounds); !played)
            return played;
    }
    hovered = true;
    pressed = true;
    return {};
}

std::expected<void, StarException> ButtonWidget::hide() {
    auto hidden = Widget::hide();
    if (!hidden)
        return std::unexpected(std::move(hidden.error()));
    pressed = false;
    hovered = false;
    return {};
}

void ButtonWidget::set_callback(WidgetCallbackFunc newCallback) {
    callback = std::move(newCallback);
}

std::shared_ptr<ButtonGroup> ButtonWidget::button_group() const {
    return buttonGroup.lock();
}

void ButtonWidget::set_button_group(std::shared_ptr<ButtonGroup> newGroup, int id) {
    if (auto oldGroup = buttonGroup.lock()) {
        if (oldGroup == newGroup)
            return;
        oldGroup->remove_button(*this);
    }

    buttonGroup = newGroup;
    if (newGroup) {
        set_checkable(true);
        newGroup->add_button(*this, id);
    }
}

int ButtonWidget::button_group_id() {
    if (auto group = buttonGroup.lock())
        return group->id(*this);
    else
        return ButtonGroup::NO_BUTTON;
}

bool ButtonWidget::is_hovered() const {
    return hovered;
}

bool ButtonWidget::is_pressed() const {
    return pressed;
}

std::expected<void, StarException> ButtonWidget::set_pressed(bool shouldBePressed) {
    if (pressed != shouldBePressed) {
        if (pressed) {
            auto checked = check();
            if (!checked)
                return std::unexpected(std::move(checked.error()));
            if (callback) {
                auto input = context().input();
                if (!input)
                    return std::unexpected(std::move(input.error()));
                auto unlocker = input->get().unlock_clipboard();
                auto called = callback(*this);
                if (!called)
                    return std::unexpected(std::move(called.error()));
            }
        }
        pressed = shouldBePressed;
    }
    return {};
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
    // might cause button groups to have multiple selected against its rules, be careful with direct poking, use check()
    // instead.
    checked = shouldBeChecked;
}

std::expected<void, StarException> ButtonWidget::check() {
    if (checkable) {
        if (auto group = buttonGroup.lock()) {
            if (group->toggle() || !is_checked()) {
                set_checked(!group->toggle() || !is_checked());
                return group->was_checked(*this);
            }
        } else {
            set_checked(!is_checked());
        }
    }
    return {};
}

bool ButtonWidget::sustain_callback_on_down_hold() {
    return sustain;
}

void ButtonWidget::set_sustain_callback_on_down_hold(bool keepCalling) {
    sustain = keepCalling;
}

std::expected<void, StarException> ButtonWidget::set_images(String const& newBaseImage,
                                                            String const& newHoverImage,
                                                            String const& newPressedImage,
                                                            String const& newDisabledImage) {
    String disabled = newDisabledImage;
    if (disabled.empty() && !newBaseImage.empty()) {
        auto assets = context().root().assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto json = (*assets)->json("/interface.config:disabledButton");
        if (!json)
            return std::unexpected(std::move(json.error()));
        auto suffix = json->to_string();
        if (!suffix)
            return std::unexpected(std::move(suffix.error()));
        disabled = newBaseImage + *suffix;
    }
    baseImage = newBaseImage;
    hoverImage = newHoverImage;
    pressedImage = newPressedImage;
    disabledImage = std::move(disabled);
    return update_size();
}

std::expected<void, StarException> ButtonWidget::set_checked_images(String const& baseImage,
                                                                    String const& hoverImage,
                                                                    String const& pressedImage,
                                                                    String const& disabledImage) {
    String disabled = disabledImage;
    if (!baseImage.empty() && disabled.empty()) {
        auto assets = context().root().assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto json = (*assets)->json("/interface.config:disabledButton");
        if (!json)
            return std::unexpected(std::move(json.error()));
        auto suffix = json->to_string();
        if (!suffix)
            return std::unexpected(std::move(suffix.error()));
        disabled = baseImage + *suffix;
    }
    hasCheckedImages = !baseImage.empty();
    baseImageChecked = baseImage;
    hoverImageChecked = hoverImage;
    pressedImageChecked = pressedImage;
    disabledImageChecked = std::move(disabled);
    return update_size();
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
    pressed = false;
}

void ButtonWidget::enable() {
    disabled = false;
}

void ButtonWidget::set_enabled(bool enabled) {
    disabled = !enabled;
    pressed &= enabled;  // and off the pressed flag if the button is no longer enabled.
}

void ButtonWidget::set_invisible(bool makeInvisible) {
    invisible = makeInvisible;
}

RectI ButtonWidget::get_scissor_rect() const {
    if (pressed || (checked && !hasCheckedImages)) {
        return RectI::with_size(screen_position() + pressedOffset, size());
    }
    return RectI::with_size(screen_position(), size());
}

std::expected<void, StarException> ButtonWidget::draw_button_part(String const& image,
                                                                  Vec2F const& position) {
    auto imageSize = context().texture_size(image);
    if (!imageSize)
        return std::unexpected(std::move(imageSize.error()));
    return context().draw_interface_quad(image, position + Vec2F(buttonBoundSize - *imageSize) / 2);
}

std::expected<void, StarException> ButtonWidget::update_size() {
    if (invisible || baseImage.empty())
        return {};
    auto baseSize = context().texture_size(baseImage);
    if (!baseSize)
        return std::unexpected(std::move(baseSize.error()));
    auto bounds = *baseSize;
    for (auto image : {std::cref(hoverImage), std::cref(pressedImage), std::cref(baseImageChecked),
                       std::cref(hoverImageChecked), std::cref(pressedImageChecked),
                       std::cref(disabledImageChecked)}) {
        if (!image.get().empty()) {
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
