import std;
import star.format;
import star.json;
import star.json_schema;
import star.vector;
import star.input_event;
import star.string;
import star.assets;
import star.content_runtime;
import star.image_metadata_database;
import star.gui_context;
import star.widget;
import star.button_widget;
import star.image_widget;
import star.pane;
import star.slider_bar;

namespace Star {

std::expected<SpinnerButtons, StarException>
SpinnerButtons::attach(Widget& container, ButtonWidget::Defaults& defaults, int offset,
                       ButtonWidget::Images left, ButtonWidget::Images right,
                       WidgetCallbackFunc backward, WidgetCallbackFunc forward) {
    auto make = [&](ButtonWidget::Images images, WidgetCallbackFunc callback)
        -> std::expected<std::shared_ptr<ButtonWidget>, StarException> {
        auto button = ButtonWidget::create(container.context(), defaults);
        if (!button)
            return button;
        if (auto set = (*button)->set_images(std::move(images), {}, defaults); !set)
            return std::unexpected(std::move(set.error()));
        (*button)->set_callback(std::move(callback));
        return button;
    };
    auto down = make(std::move(left), std::move(backward));
    if (!down)
        return std::unexpected(std::move(down.error()));
    auto up = make(std::move(right), std::move(forward));
    if (!up)
        return std::unexpected(std::move(up.error()));
    if (!std::in_range<int>(std::int64_t{offset} + (*up)->size()[0]))
        return std::unexpected(GuiException("Spinner extent out of range"));
    (*up)->set_position({offset, 0});
    if (auto added = container.add_child("down", *down); !added)
        return std::unexpected(std::move(added.error()));
    if (auto added = container.add_child("up", *up); !added)
        return std::unexpected(std::move(added.error()));
    container.disable_scissoring();
    container.mark_as_container();
    container.determine_size_from_children();
    return SpinnerButtons{std::move(*down), std::move(*up)};
}

SliderBarWidget::SliderBarWidget(ConstructionKey, GuiContext& context) : Widget(context) {
    mark_as_container();
    disable_scissoring();
}

std::expected<std::shared_ptr<SliderBarWidget>, StarException>
SliderBarWidget::create(GuiContext& context, String const& grid, bool showSpinner,
                        ButtonWidget::Defaults& defaults,
                        std::optional<ButtonWidget::Images> images) {
    auto binding = context.content().pin();
    auto const& content = binding.snapshot();
    auto slider = std::make_shared<SliderBarWidget>(ConstructionKey{}, context);
    auto image = ImageWidget::create(context, grid);
    if (!image)
        return std::unexpected(std::move(image.error()));
    slider->grid_ = std::move(*image);
    Json config;
    if (showSpinner || !images) {
        auto assets = content.get<Assets>();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto settings = (*assets)->json("/interface.config:slider");
        if (!settings)
            return std::unexpected(std::move(settings.error()));
        config = std::move(*settings);
    }
    if (!images) {
        auto base = config.get<String>("jog");
        if (!base)
            return std::unexpected(std::move(base.error()));
        images.emplace().base = std::move(*base);
    }
    auto jog = ButtonWidget::create(context, defaults);
    if (!jog)
        return std::unexpected(std::move(jog.error()));
    slider->jog_ = std::move(*jog);
    if (auto set = slider->jog_->set_images(std::move(*images), {}, defaults); !set)
        return std::unexpected(std::move(set.error()));
    slider->jog_->set_pressed_offset({0, 0});
    if (showSpinner) {
        struct Arrows {
            String left, leftHover, right, rightHover;
            std::int64_t padding;
        } style;
        using json_fields::read_required;
        static constexpr auto ARROWS =
            json_read_schema(read_required("leftBase", &Arrows::left),
                             read_required("leftHover", &Arrows::leftHover),
                             read_required("rightBase", &Arrows::right),
                             read_required("rightHover", &Arrows::rightHover),
                             read_required("defaultPadding", &Arrows::padding));
        if (auto read = ARROWS.read_into(config, style); !read)
            return std::unexpected(std::move(read.error()));
        auto metadata = content.get<ImageMetadataDatabase>();
        if (!metadata)
            return std::unexpected(std::move(metadata.error()));
        auto size = (*metadata)->image_size(style.left);
        if (!size)
            return std::unexpected(std::move(size.error()));
        if (!std::in_range<int>(style.padding))
            return std::unexpected(GuiException("Slider padding out of range"));
        auto const origin = std::int64_t{(*size)[0]} + style.padding;
        auto const end = origin + slider->grid_->size()[0];
        if (!std::in_range<int>(origin) || !std::in_range<int>(end) ||
            !std::in_range<int>(end + style.padding))
            return std::unexpected(GuiException("Slider extent out of range"));
        slider->grid_->set_position({static_cast<int>(origin), 0});
        auto step = [owner = std::weak_ptr(slider)](int direction) {
            return [owner, direction](Widget&) -> std::expected<void, StarException> {
                auto target = owner.lock();
                if (!target)
                    return std::unexpected(GuiException("Slider callback target no longer exists"));
                auto value = target->sliderValue_ + std::int64_t{direction} * target->delta_;
                return target->set_val(
                    static_cast<int>(std::clamp<std::int64_t>(value, target->low_, target->high_)));
            };
        };
        auto spinner = std::make_shared<Widget>(context);
        auto arrows =
            SpinnerButtons::attach(*spinner, defaults, static_cast<int>(end + style.padding),
                                   {std::move(style.left), std::move(style.leftHover), {}, {}},
                                   {std::move(style.right), std::move(style.rightHover), {}, {}},
                                   step(-1), step(1));
        if (!arrows)
            return std::unexpected(std::move(arrows.error()));
        slider->arrows_ = std::move(*arrows);
        if (auto added = slider->add_child("spinner", std::move(spinner)); !added)
            return std::unexpected(std::move(added.error()));
    }
    if (auto added = slider->add_child("grid", slider->grid_); !added)
        return std::unexpected(std::move(added.error()));
    if (auto added = slider->add_child("jog", slider->jog_); !added)
        return std::unexpected(std::move(added.error()));
    return slider;
}

std::expected<void, StarException> SliderBarWidget::set_range(int low, int high, int delta) {
    if (high < low)
        high = low == std::numeric_limits<int>::max() ? low : low + 1;
    dirty_ |= low_ != low || high_ != high;
    low_ = low;
    high_ = high;
    delta_ = std::max(1, delta);
    return set_val(sliderValue_, false);
}

std::expected<void, StarException> SliderBarWidget::set_range(Vec2I const& range, int delta) {
    return set_range(range[0], range[1], delta);
}

std::expected<void, StarException> SliderBarWidget::set_val(int val, bool callbackIfChanged) {
    auto const next = std::clamp(val, low_, high_);
    if (next == sliderValue_)
        return {};
    sliderValue_ = next;
    dirty_ = true;
    if (callbackIfChanged && callback_) {
        auto owner = shared_from_this();
        auto callback = callback_;
        return (*callback)(*this);
    }
    return {};
}

int SliderBarWidget::val() const {
    return sliderValue_;
}

void SliderBarWidget::set_enabled(bool enabled) {
    if (enabled_ == enabled)
        return;
    enabled_ = enabled;
    if (!enabled)
        cancel_drag_();
    jog_->set_enabled(enabled);
    if (arrows_.down) {
        arrows_.down->set_enabled(enabled);
        arrows_.up->set_enabled(enabled);
    }
}

void SliderBarWidget::set_callback(WidgetCallbackFunc callback) {
    callback_ = callback ? std::make_shared<WidgetCallbackFunc>(std::move(callback)) : nullptr;
}

std::expected<void, StarException> SliderBarWidget::update(float dt) {
    // Consume the last sample on update even when press, motion and release shared a tick.
    if (drag_) {
        auto const target = drag_->target;
        if (drag_->released)
            drag_.reset();
        int const width = grid_->size()[0];
        if (width > 0 && target != jog_->relative_position()[0]) {
            auto const x =
                std::clamp<std::int64_t>(target + jog_->size()[0] / 2 - grid_->position()[0], 0,
                                         width);
            auto const span = std::int64_t{high_} - low_;
            if (auto set = set_val(static_cast<int>(low_ + x * span / width), true); !set)
                return set;
        }
    }
    int const origin = grid_->position()[0];
    int const width = std::max(0, grid_->size()[0]);
    int const jogWidth = jog_->size()[0];
    if (dirty_ || origin != origin_ || width != width_ || jogWidth != jogWidth_) {
        auto const span = std::int64_t{high_} - low_;
        auto const distance = (std::int64_t{sliderValue_} - low_) * width;
        auto const x = origin + (span ? distance / span : 0) - jogWidth / 2;
        if (!std::in_range<int>(x))
            return std::unexpected(GuiException("Slider position out of range"));
        jog_->set_position_if_changed({static_cast<int>(x), 0});
        origin_ = origin;
        width_ = width;
        jogWidth_ = jogWidth;
        dirty_ = false;
    }
    return Widget::update(dt);
}

void SliderBarWidget::reset_focus_state() noexcept {
    Widget::reset_focus_state();
    if (drag_) {
        jog_->reset_pointer_state();
        drag_.reset();
    }
}

void SliderBarWidget::cancel_drag_() {
    if (!drag_)
        return;
    if (auto pane = window())
        pane->get().remove_focus(*this);
    reset_focus_state();
}

std::expected<void, StarException> SliderBarWidget::hide() {
    if (auto reset = cancel_pointer_input(); !reset)
        return reset;
    return Widget::hide();
}

std::expected<void, StarException> SliderBarWidget::cancel_pointer_input() {
    cancel_drag_();
    return Widget::cancel_pointer_input();
}

std::expected<bool, StarException> SliderBarWidget::send_event(InputEvent const& event) {
    if (!visible || !enabled_)
        return false;
    auto down = std::get_if<MouseButtonDownEvent>(&event);
    auto up = std::get_if<MouseButtonUpEvent>(&event);
    bool const start = down && down->mouseButton == MouseButton::Left;
    bool const finish = up && up->mouseButton == MouseButton::Left;
    if (!start &&
        !(drag_ && !drag_->released && (finish || std::holds_alternative<MouseMoveEvent>(event))))
        return Widget::send_event(event);
    auto mouse = context().mouse_position(event);
    if (!mouse)
        return false;
    if (start) {
        if (!jog_->in_member(*mouse))
            return Widget::send_event(event);
        if (auto result = focus(); !result)
            return std::unexpected(std::move(result.error()));
        if (!focused || !enabled_ || !visible || !jog_->in_member(*mouse))
            return false;
        drag_ = Drag{std::int64_t{mouse->x()} - jog_->screen_position().x(),
                     jog_->relative_position()[0]};
    } else {
        drag_->target = std::int64_t{mouse->x()} - screen_position().x() - drag_->grab;
        if (finish) {
            auto pending = *drag_;
            drag_.reset();
            if (auto result = blur(); !result)
                return std::unexpected(std::move(result.error()));
            pending.released = true;
            drag_ = pending;
        }
    }
    if (auto result = Widget::send_event(event); !result)
        return result;
    return true;
}

}  // namespace Star
