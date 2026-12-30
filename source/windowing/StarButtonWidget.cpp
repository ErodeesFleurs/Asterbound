import std;
import star.format;
import star.json;
import star.json_schema;
import star.json_codec;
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
import star.asset_texture_group;
import star.root;
import star.anchor_types;
import star.text_painter;
import star.gui_context;
import star.widget;
import star.button_group;
import star.button_widget;
import star.input;

namespace Star {

ButtonWidget::ButtonWidget(GuiContext& context) : Widget(context) {}

ButtonWidget::ButtonWidget(ConstructionKey, GuiContext& context) : ButtonWidget(context) {}

std::expected<std::shared_ptr<ButtonWidget>, StarException>
ButtonWidget::create(GuiContext& context) {
    auto button = std::make_shared<ButtonWidget>(ConstructionKey{}, context);
    if (auto initialized = button->initialize(); !initialized)
        return std::unexpected(std::move(initialized.error()));
    return button;
}

std::expected<std::shared_ptr<ButtonWidget>, StarException>
ButtonWidget::create(GuiContext& context, Defaults& defaults) {
    if (!defaults.sounds_) {
        if (auto loaded = defaults.load_(context); !loaded)
            return std::unexpected(std::move(loaded.error()));
    }
    auto button = std::make_shared<ButtonWidget>(ConstructionKey{}, context);
    button->pressedOffset_ = defaults.pressedOffset_;
    button->textStyle_ = defaults.textStyle_;
    button->sounds_ = defaults.sounds_;
    return button;
}

std::expected<void, StarException> ButtonWidget::initialize() {
    Defaults defaults;
    if (auto loaded = defaults.load_(context()); !loaded)
        return loaded;
    pressedOffset_ = defaults.pressedOffset_;
    textStyle_ = std::move(defaults.textStyle_);
    sounds_ = std::move(defaults.sounds_);
    return {};
}

std::expected<void, StarException> ButtonWidget::Defaults::load_(GuiContext& context) {
    auto assets = context.root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/interface.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    static constexpr auto STYLE =
        json_read_schema(json_fields::read_required("buttonPressedOffset",
                                                    &Defaults::pressedOffset_),
                         json_fields::read_required("buttonTextStyle", &Defaults::textStyle_,
                                                    [](Json const& value) {
                                                        return TextStyle::create(value);
                                                    }));
    if (auto read = STYLE.read_into(*config, *this); !read)
        return read;
    auto sounds = std::make_shared<Sounds>();
    for (auto [key, target] : {std::pair{"buttonClickSound", &Sounds::click},
                               std::pair{"buttonReleaseSound", &Sounds::release},
                               std::pair{"buttonHoverSound", &Sounds::hover},
                               std::pair{"buttonHoverOffSound", &Sounds::hoverOff}}) {
        auto value = config->find(std::string_view(key));
        if (!value)
            return std::unexpected(std::move(value.error()));
        if (!*value)
            continue;
        auto list = json_decode<StringList>((*value)->get());
        if (!list) {
            if (auto logged = context.root().logger().warn("Ignoring malformed {}: {}", key,
                                                           list.error().what());
                !logged)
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
        return button;
    if (auto images = (*button)->set_images(baseImage, hoverImage, pressedImage, disabledImage);
        !images)
        return std::unexpected(std::move(images.error()));
    (*button)->set_callback(std::move(callback));
    return button;
}

std::expected<void, StarException> ButtonWidget::render_impl() {
    if (is_pressed() && sustain_callback_on_down_hold() && callback_) {
        if (auto called = invoke_callback_(); !called || !render_active())
            return called;
    }

    bool const pressed = is_pressed();
    auto const position = Vec2F(screen_position() + visual_offset_());
    bool const selected = checked_ && !checkedImages_.base.empty();
    auto const& images = selected ? checkedImages_ : images_;
    std::optional<std::reference_wrapper<String const>> image;
    if (disabled_)
        image = std::cref(images.disabled);
    else if ((pressed || highlighted_) && !images.pressed.empty())
        image = std::cref(images.pressed);
    else if ((pressed || hovered_ || highlighted_) && !images.hover.empty())
        image = std::cref(images.hover);
    else if (selected || !invisible_)
        image = std::cref(images.base);
    if (image && !image->get().empty()) {
        ImageScriptScope scope(images.script);
        if (auto drawn =
                context().draw_centered_interface_quad(image->get(), position, buttonBoundSize_);
            !drawn)
            return drawn;
    }
    if (!overlayImage_.empty()) {
        ImageScriptScope scope(overlayScript_);
        if (auto drawn =
                context().draw_centered_interface_quad(overlayImage_, position, buttonBoundSize_);
            !drawn)
            return drawn;
    }
    if (!text_.empty()) {
        auto& gui = context();
        auto style = gui.set_text_style(textStyle_);
        if (!style)
            return std::unexpected(std::move(style.error()));
        style->get().color = disabled_                       ? fontColorDisabled_
                             : checked_ && fontColorChecked_ ? *fontColorChecked_
                                                             : fontColor_;
        auto textPosition = position + Vec2F(textOffset_);
        auto const extent = size();
        if (hTextAnchor_ == HorizontalAnchor::HMidAnchor)
            textPosition += Vec2F(extent) / 2;
        else
            textPosition +=
                Vec2F(Vec2I(hTextAnchor_ == HorizontalAnchor::RightAnchor ? extent.x() : 0,
                            extent.y() / 2));
        auto rendered = gui.render_interface_text(text_, {textPosition, hTextAnchor_,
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

void ButtonWidget::reset_pointer_state() noexcept {
    hovered_ = false;
    pressState_ = PressState::Released;
}

std::expected<void, StarException> ButtonWidget::press_from_pointer_() {
    if (!is_pressed()) {
        if (auto played = play_button_sound(context(), sounds_->click); !played)
            return played;
    }
    return set_pressed(true);
}

std::expected<bool, StarException> ButtonWidget::send_event(InputEvent const& event) {
    if (!visible || disabled_)
        return false;

    if (auto down = std::get_if<MouseButtonDownEvent>(&event);
        down && down->mouseButton == MouseButton::Left) {
        auto const mouse = context().mouse_position(event);
        if (!mouse)
            return false;
        if (!in_member(*mouse)) {
            if (auto blurred = blur(); !blurred)
                return std::unexpected(std::move(blurred.error()));
            return false;
        }
        if (auto pressed = press_from_pointer_(); !pressed)
            return std::unexpected(std::move(pressed.error()));
        if (!callback_)
            return false;
        if (auto focused = focus(); !focused) {
            reset_pointer_state();
            return std::unexpected(std::move(focused.error()));
        }
        return true;
    }

    if (auto up = std::get_if<MouseButtonUpEvent>(&event);
        up && up->mouseButton == MouseButton::Left && pressState_ == PressState::Pressed) {
        if (!context().mouse_position(event))
            return false;
        if (auto played = play_button_sound(context(), sounds_->release); !played) {
            pressState_ = PressState::Released;
            return std::unexpected(std::move(played.error()));
        }
        if (auto released = set_pressed(false); !released)
            return std::unexpected(std::move(released.error()));
    }
    return false;
}

std::expected<void, StarException> ButtonWidget::cancel_pointer_input() {
    reset_pointer_state();
    return Widget::cancel_pointer_input();
}

std::expected<void, StarException> ButtonWidget::mouse_over() {
    if (!visible || disabled_ || hovered_)
        return {};
    if (auto played = play_button_sound(context(), sounds_->hover); !played)
        return played;
    hovered_ = true;
    return {};
}

std::expected<void, StarException> ButtonWidget::mouse_out() {
    bool const playHoverOff = !disabled_ && hovered_;
    reset_pointer_state();
    if (playHoverOff)
        return play_button_sound(context(), sounds_->hoverOff);
    return {};
}

std::expected<void, StarException> ButtonWidget::mouse_return_still_down() {
    if (!visible || disabled_)
        return {};
    if (auto pressed = press_from_pointer_(); !pressed)
        return pressed;
    hovered_ = true;
    return {};
}

std::expected<void, StarException> ButtonWidget::hide() {
    reset_pointer_state();
    return Widget::hide();
}

void ButtonWidget::set_callback(WidgetCallbackFunc newCallback) {
    callback_ =
        newCallback ? std::make_shared<WidgetCallbackFunc>(std::move(newCallback)) : nullptr;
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
    return hovered_;
}

bool ButtonWidget::is_pressed() const {
    return pressState_ != PressState::Released;
}

std::uint32_t ButtonWidget::press_id() const noexcept {
    return pressId_;
}

std::expected<void, StarException> ButtonWidget::set_pressed(bool shouldBePressed) {
    if (shouldBePressed) {
        if (pressState_ != PressState::Pressed)
            ++pressId_;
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
    return checkable_;
}

void ButtonWidget::set_checkable(bool allowChecking) {
    checkable_ = allowChecking;
}

bool ButtonWidget::is_highlighted() const {
    return highlighted_;
}

void ButtonWidget::set_highlighted(bool shouldHighlight) {
    highlighted_ = shouldHighlight;
}

bool ButtonWidget::is_checked() const {
    return checked_;
}

void ButtonWidget::set_checked(bool shouldBeChecked) {
    if (checked_ == shouldBeChecked)
        return;
    checked_ = shouldBeChecked;
    if (auto group = button_group())
        group->invalidate_selection_();
}

std::expected<void, StarException> ButtonWidget::check() {
    if (!checkable_)
        return {};
    if (auto group = button_group()) {
        if (group->toggle() || !checked_)
            return group->check_(std::static_pointer_cast<ButtonWidget>(shared_from_this()));
    } else {
        checked_ = !checked_;
    }
    return {};
}

bool ButtonWidget::sustain_callback_on_down_hold() const {
    return sustain_;
}

void ButtonWidget::set_sustain_callback_on_down_hold(bool keepCalling) {
    sustain_ = keepCalling;
}

struct ButtonWidget::ImageUpdate {
    Images& paths;
    bool automatic = !paths.base.empty() && paths.disabled.empty();
    String generated{};
};

// Compare the original request, not just its resolved path: a literal disabled image
// must stay fixed if a later reload changes the default suffix.
static bool same_images(ButtonWidget::Images const& images, bool automatic, String const& base,
                        String const& hover, String const& pressed, String const& disabled) {
    return images.base == base && images.hover == hover && images.pressed == pressed &&
           (automatic ? disabled.empty() : images.disabled == disabled);
}

static std::expected<String, StarException> disabled_image(GuiContext& context, String const& base,
                                                           std::optional<String>& suffix) {
    if (!suffix) {
        auto assets = context.root().assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto value = (*assets)->json_as<String>("/interface.config:disabledButton");
        if (!value)
            return std::unexpected(std::move(value.error()));
        suffix = std::move(*value);
    }
    return base + *suffix;
}

std::expected<void, StarException> ButtonWidget::set_images(Images normal, Images selected,
                                                            Defaults& defaults) {
    if (imageRevision_ && !invisible_ && images_.script == normal.script &&
        checkedImages_.script == selected.script &&
        same_images(images_, autoDisabled_, normal.base, normal.hover, normal.pressed,
                    normal.disabled) &&
        same_images(checkedImages_, autoDisabledChecked_, selected.base, selected.hover,
                    selected.pressed, selected.disabled))
        return refresh_images_(true);
    if (auto sized = update_size_({normal}, {selected}, defaults.disabledSuffix_); !sized)
        return sized;
    images_ = std::move(normal);
    checkedImages_ = std::move(selected);
    return {};
}

std::expected<void, StarException> ButtonWidget::set_images(String const& base, String const& hover,
                                                            String const& pressed,
                                                            String const& disabled) {
    if (imageRevision_ && !invisible_ && images_.script == ImageScriptScope::current() &&
        same_images(images_, autoDisabled_, base, hover, pressed, disabled))
        return refresh_images_(true);
    Images normal{base, hover, pressed, disabled};
    std::optional<String> suffix;
    if (auto sized = update_size_({normal}, {checkedImages_, autoDisabledChecked_}, suffix); !sized)
        return sized;
    images_ = std::move(normal);
    return {};
}

std::expected<void, StarException> ButtonWidget::set_checked_images(String const& base,
                                                                    String const& hover,
                                                                    String const& pressed,
                                                                    String const& disabled) {
    if (imageRevision_ && !invisible_ && checkedImages_.script == ImageScriptScope::current() &&
        same_images(checkedImages_, autoDisabledChecked_, base, hover, pressed, disabled))
        return refresh_images_(true);
    Images selected{base, hover, pressed, disabled};
    std::optional<String> suffix;
    if (auto sized = update_size_({images_, autoDisabled_}, {selected}, suffix); !sized)
        return sized;
    checkedImages_ = std::move(selected);
    return {};
}

void ButtonWidget::set_overlay_image(String const& newOverlayImage) {
    if (overlayImage_ != newOverlayImage)
        overlayImage_ = newOverlayImage;
    overlayScript_ = ImageScriptScope::current();
}

Vec2I const& ButtonWidget::pressed_offset() const {
    return pressedOffset_;
}

void ButtonWidget::set_pressed_offset(Vec2I const& offset) {
    pressedOffset_ = offset;
}

String const& ButtonWidget::get_text() const {
    return text_;
}

void ButtonWidget::set_text(String const& newText) {
    text_ = newText;
}

void ButtonWidget::set_font_size(int size) {
    textStyle_.fontSize = size;
}

void ButtonWidget::set_font_directives(String directives) {
    textStyle_.directives = directives;
}

void ButtonWidget::set_text_offset(Vec2I offset) {
    textOffset_ = offset;
}

void ButtonWidget::set_text_align(HorizontalAnchor hAnchor) {
    hTextAnchor_ = hAnchor;
}

void ButtonWidget::set_font_color(Color color) {
    fontColor_ = color.to_rgba();
}

void ButtonWidget::set_font_color_disabled(Color color) {
    fontColorDisabled_ = color.to_rgba();
}

void ButtonWidget::set_font_color_checked(Color color) {
    fontColorChecked_ = color.to_rgba();
}

// Although ButtonWidget wraps other widgets from time to time.  These should never be "accessible"
std::shared_ptr<Widget> ButtonWidget::get_child_at(Vec2I const&) {
    return {};
}

void ButtonWidget::disable() {
    set_enabled(false);
}

void ButtonWidget::enable() {
    set_enabled(true);
}

void ButtonWidget::set_enabled(bool enabled) {
    disabled_ = !enabled;
    if (disabled_)
        reset_pointer_state();
}

void ButtonWidget::set_invisible(bool makeInvisible) {
    invisible_ = makeInvisible;
}

Vec2I ButtonWidget::visual_offset_() const {
    return is_pressed() || (checked_ && checkedImages_.base.empty()) ? pressedOffset_ : Vec2I{};
}

RectI ButtonWidget::get_scissor_rect() const {
    return RectI::with_size(screen_position() + visual_offset_(), size());
}

void ButtonWidget::set_size(Vec2I const& size) {
    imageSized_ = false;
    Widget::set_size(size);
}

std::expected<bool, StarException> ButtonWidget::setup_draw_region(RectI const& region) {
    // Even a previously clipped button can grow into the visible region on reload.
    if (auto refreshed = refresh_images_(false); !refreshed)
        return std::unexpected(std::move(refreshed.error()));
    return Widget::setup_draw_region(region);
}

std::expected<void, StarException> ButtonWidget::refresh_images_(bool resize) {
    if (invisible_ || images_.base.empty())
        return {};
    auto textures = context().asset_texture_group();
    if (!textures)
        return std::unexpected(std::move(textures.error()));
    if (textures->get().revision() != imageRevision_) {
        std::optional<String> suffix;
        return update_size_({images_, autoDisabled_}, {checkedImages_, autoDisabledChecked_},
                            suffix, resize || imageSized_);
    }
    // Explicit image setters restore natural sizing, unlike a background reload.
    if (resize && !imageSized_) {
        Widget::set_size(Vec2I(buttonBoundSize_));
        imageSized_ = true;
    }
    return {};
}

std::expected<void, StarException> ButtonWidget::update_size_(ImageUpdate normal,
                                                              ImageUpdate selected,
                                                              std::optional<String>& suffix,
                                                              bool resize) {
    std::uint64_t revision{};
    if (!invisible_ && !normal.paths.base.empty()) {
        auto textures = context().asset_texture_group();
        if (!textures)
            return std::unexpected(std::move(textures.error()));
        revision = textures->get().revision();
    }

    // Stage generated paths as well as bounds: a failure in either state must
    // leave the previous images and revision intact so the next draw retries.
    Vec2U bounds{};
    for (bool checked : {false, true}) {
        auto& change = checked ? selected : normal;
        auto& paths = change.paths;
        if (change.automatic && (paths.disabled.empty() || revision != imageRevision_)) {
            auto generated = disabled_image(context(), paths.base, suffix);
            if (!generated)
                return std::unexpected(std::move(generated.error()));
            change.generated = std::move(*generated);
        }
        if (!revision)
            continue;
        ImageScriptScope scope(paths.script);
        auto const& disabled = change.generated.empty() ? paths.disabled : change.generated;
        // Legacy layouts use oversized placeholders for the normal disabled image.
        // Only the checked disabled image contributes to layout and hit bounds.
        std::array const images{std::cref(paths.base), std::cref(paths.hover),
                                std::cref(paths.pressed), std::cref(disabled)};
        for (auto image : std::span(images).first(checked ? 4 : 3)) {
            if (image.get().empty())
                continue;
            auto imageSize = context().texture_size(image.get());
            if (!imageSize)
                return std::unexpected(std::move(imageSize.error()));
            bounds = bounds.piecewise_max(*imageSize);
        }
    }
    if (!normal.generated.empty())
        normal.paths.disabled = std::move(normal.generated);
    if (!selected.generated.empty())
        selected.paths.disabled = std::move(selected.generated);
    autoDisabled_ = normal.automatic;
    autoDisabledChecked_ = selected.automatic;
    imageRevision_ = revision;
    if (revision) {
        buttonBoundSize_ = bounds;
        if (resize) {
            Widget::set_size(Vec2I(bounds));
            imageSized_ = true;
        }
    }
    return {};
}

}  // namespace Star
