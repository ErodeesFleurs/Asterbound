import std;
import star.format;
import star.json;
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
import star.image_widget;
import star.scroll_area;

import star.math_common;
namespace Star {

// TODO: I hate these hardcoded values.  Please smite with fire.
static int const SCROLL_AREA_BORDER = 9;
static int const SCROLL_BUTTON_STACK_SIZE = 6;
static int const SCROLL_THUMB_SIZE = 3;
static int const SCROLL_THUMB_OVERHEAD = SCROLL_THUMB_SIZE + SCROLL_THUMB_SIZE;
static int const SCROLL_BAR_TRACK_OVERHEAD =
    SCROLL_BUTTON_STACK_SIZE + SCROLL_BUTTON_STACK_SIZE + SCROLL_THUMB_OVERHEAD;
static std::chrono::milliseconds const SCROLL_ADVANCE_TIMER{100};

ScrollThumb::ScrollThumb(GuiContext& context, GuiDirection direction) : Widget(context) {
    hovered_ = false;
    pressed_ = false;
    direction_ = direction;
}

std::expected<std::shared_ptr<ScrollThumb>, StarException>
ScrollThumb::create(GuiContext& context, GuiDirection direction) {
    auto thumb = std::shared_ptr<ScrollThumb>(new ScrollThumb(context, direction));
    auto assets = context.root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto images = (*assets)->json("/interface.config:scrollArea.thumbs");
    if (!images)
        return std::unexpected(std::move(images.error()));
    auto configured = thumb->set_images(*images);
    if (!configured)
        return std::unexpected(std::move(configured.error()));
    return thumb;
}

void ScrollThumb::set_images(ImageStretchSet const& base, ImageStretchSet const& hover,
                             ImageStretchSet const& pressed) {
    baseThumb_ = base;
    hoverThumb_ = hover;
    pressedThumb_ = pressed;
}

std::expected<void, StarException> ScrollThumb::set_images(Json const& images) {
    auto direction =
        images.get(direction_ == GuiDirection::Vertical ? std::string_view("vertical")
                                                        : std::string_view("horizontal"));
    if (!direction)
        return std::unexpected(std::move(direction.error()));
    ImageStretchSet base{}, hover{}, pressed{};
    for (auto entry : {std::pair{std::string_view("base"), std::ref(base)},
                       std::pair{std::string_view("hover"), std::ref(hover)},
                       std::pair{std::string_view("pressed"), std::ref(pressed)}}) {
        auto state = direction->get(entry.first);
        if (!state)
            return std::unexpected(std::move(state.error()));
        auto begin = state->get_string("begin");
        if (!begin)
            return std::unexpected(std::move(begin.error()));
        auto end = state->get_string("end");
        if (!end)
            return std::unexpected(std::move(end.error()));
        auto inner = state->get_string("inner");
        if (!inner)
            return std::unexpected(std::move(inner.error()));
        entry.second.get().begin = std::move(*begin);
        entry.second.get().end = std::move(*end);
        entry.second.get().inner = std::move(*inner);
    }
    set_images(base, hover, pressed);
    return {};
}

bool ScrollThumb::is_hovered() const {
    return hovered_;
}

bool ScrollThumb::is_pressed() const {
    return pressed_;
}

void ScrollThumb::set_hovered(bool hovered) {
    hovered_ = hovered;
}

void ScrollThumb::set_pressed(bool pressed) {
    pressed_ = pressed;
}

std::expected<void, StarException> ScrollThumb::mouse_over() {
    set_hovered(true);
    return {};
}

std::expected<void, StarException> ScrollThumb::mouse_out() {
    set_hovered(false);
    return {};
}

std::expected<void, StarException> ScrollThumb::render_impl() {
    ImageStretchSet workingSet = baseThumb_;
    if (is_hovered())
        workingSet = hoverThumb_;
    if (is_pressed())
        workingSet = pressedThumb_;

    if (workingSet.fully_populated()) {
        return context().draw_image_stretch_set(workingSet,
                                                RectF::with_size(Vec2F(screen_position()),
                                                                 Vec2F(size())),
                                                direction_);
    }
    return {};
}

std::expected<Vec2U, StarException> ScrollThumb::base_size() const {
    return context().texture_size(baseThumb_.begin);
}

ScrollBar::ScrollBar(GuiContext& context, GuiDirection direction)
    : Widget(context),
      direction_(direction) {}

std::expected<std::shared_ptr<ScrollBar>, StarException>
ScrollBar::create(GuiContext& context, GuiDirection direction, WidgetCallbackFunc forward,
                  WidgetCallbackFunc backward) {
    auto bar = std::shared_ptr<ScrollBar>(new ScrollBar(context, direction));
    auto initialized = bar->initialize_(std::move(forward), std::move(backward));
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return bar;
}

std::expected<void, StarException> ScrollBar::initialize_(WidgetCallbackFunc forward,
                                                          WidgetCallbackFunc backward) {
    auto forwardButton = ButtonWidget::create(context());
    if (!forwardButton)
        return std::unexpected(std::move(forwardButton.error()));
    forward_ = *forwardButton;
    forward_->set_callback(std::move(forward));
    forward_->set_sustain_callback_on_down_hold(true);
    forward_->set_pressed_offset({0, 0});
    auto backwardButton = ButtonWidget::create(context());
    if (!backwardButton)
        return std::unexpected(std::move(backwardButton.error()));
    backward_ = *backwardButton;
    backward_->set_callback(std::move(backward));
    backward_->set_sustain_callback_on_down_hold(true);
    backward_->set_pressed_offset({0, 0});
    auto thumb = ScrollThumb::create(context(), direction_);
    if (!thumb)
        return std::unexpected(std::move(thumb.error()));
    thumb_ = *thumb;
    auto assets = context().root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto images = (*assets)->json("/interface.config:scrollArea.buttons");
    if (!images)
        return std::unexpected(std::move(images.error()));
    auto configured = set_button_images(*images);
    if (!configured)
        return std::unexpected(std::move(configured.error()));
    auto addedThumb = add_child("thumb", thumb_);
    if (!addedThumb)
        return std::unexpected(std::move(addedThumb.error()));
    auto addedForward = add_child("forward", forward_);
    if (!addedForward)
        return std::unexpected(std::move(addedForward.error()));
    return add_child("backward", backward_);
}

std::expected<void, StarException> ScrollBar::set_button_images(Json const& images) {
    auto direction =
        images.get(direction_ == GuiDirection::Vertical ? std::string_view("vertical")
                                                        : std::string_view("horizontal"));
    if (!direction)
        return std::unexpected(std::move(direction.error()));
    for (auto entry : {std::pair{std::string_view("forward"), std::ref(*forward_)},
                       std::pair{std::string_view("backward"), std::ref(*backward_)}}) {
        auto state = direction->get(entry.first);
        if (!state)
            return std::unexpected(std::move(state.error()));
        auto base = state->get_string("base");
        if (!base)
            return std::unexpected(std::move(base.error()));
        auto hover = state->get_string("hover");
        if (!hover)
            return std::unexpected(std::move(hover.error()));
        auto pressed = state->get_string("pressed");
        if (!pressed)
            return std::unexpected(std::move(pressed.error()));
        auto configured = entry.second.get().set_images(*base, *hover, *pressed);
        if (!configured)
            return std::unexpected(std::move(configured.error()));
    }
    return {};
}

Vec2I ScrollBar::size() const {
    if (parentWidget)
        return parentWidget->get().size();
    return {};
}

std::expected<int, StarException> ScrollBar::track_size() const {
    if (parentWidget) {
        auto scrollArea = as_ref<ScrollArea>(parentWidget->get());
        if (!scrollArea)
            return std::unexpected(GuiException("Scroll bar has a non-scroll-area parent"));
        auto size = scrollArea->get().size();
        if (direction_ == GuiDirection::Vertical) {
            if (scrollArea->get().horizontal_scroll()) {
                return size[1] - (SCROLL_BAR_TRACK_OVERHEAD + SCROLL_AREA_BORDER);
            } else {
                return size[1] - SCROLL_BAR_TRACK_OVERHEAD;
            }
        } else {
            return size[0] - SCROLL_BAR_TRACK_OVERHEAD;
        }
    }

    return std::unexpected(GuiException("Somehow have a Scroll Bar without a parent."));
}

std::expected<float, StarException> ScrollBar::size_ratio() const {
    if (parentWidget) {
        auto scrollArea = as_ref<ScrollArea>(parentWidget->get());
        if (!scrollArea)
            return std::unexpected(GuiException("Scroll bar has a non-scroll-area parent"));
        if (direction_ == GuiDirection::Vertical) {
            return scrollArea->get().content_size()[1] /
                   static_cast<float>(scrollArea->get().area_size()[1]);
        } else {
            return scrollArea->get().content_size()[0] /
                   static_cast<float>(scrollArea->get().area_size()[0]);
        }
    }

    return std::unexpected(GuiException("Somehow have a Scroll Bar without a parent."));
}

std::expected<float, StarException> ScrollBar::scroll_ratio() const {
    if (parentWidget) {
        auto scrollArea = as_ref<ScrollArea>(parentWidget->get());
        if (!scrollArea)
            return std::unexpected(GuiException("Scroll bar has a non-scroll-area parent"));
        if (direction_ == GuiDirection::Vertical) {
            if (scrollArea->get().max_scroll_position()[1] == 0)
                return 0;
            return scrollArea->get().scroll_offset()[1] /
                   static_cast<float>(scrollArea->get().max_scroll_position()[1]);
        } else {
            if (scrollArea->get().max_scroll_position()[0] == 0)
                return 0;
            return scrollArea->get().scroll_offset()[0] /
                   static_cast<float>(scrollArea->get().max_scroll_position()[0]);
        }
    }
    return 0;
}

std::shared_ptr<ButtonWidget> ScrollBar::forward_button() const {
    return forward_;
}

std::shared_ptr<ButtonWidget> ScrollBar::backward_button() const {
    return backward_;
}

std::shared_ptr<ScrollThumb> ScrollBar::thumb() const {
    return thumb_;
}

std::expected<void, StarException> ScrollBar::draw_children() {
    if (parentWidget) {
        auto scrollArea = as_ref<ScrollArea>(parentWidget->get());
        if (!scrollArea)
            return std::unexpected(GuiException("Scroll bar has a non-scroll-area parent"));
        auto sizeRatioResult = size_ratio();
        if (!sizeRatioResult)
            return std::unexpected(std::move(sizeRatioResult.error()));
        auto track = track_size();
        if (!track)
            return std::unexpected(std::move(track.error()));
        auto thumbSize = thumb_->base_size();
        if (!thumbSize)
            return std::unexpected(std::move(thumbSize.error()));
        float ratio = *sizeRatioResult;
        if (ratio < 1)
            ratio = 1;

        int innerSize = static_cast<int>(std::max(0.0f, std::ceil(*track / ratio)));
        auto offsetRatio = scroll_ratio();
        if (!offsetRatio)
            return std::unexpected(std::move(offsetRatio.error()));
        int offsetBegin = static_cast<int>(std::ceil((*track - innerSize) * *offsetRatio));
        innerSize += SCROLL_THUMB_OVERHEAD;

        if (direction_ == GuiDirection::Vertical) {
            if (scrollArea->get().horizontal_scroll()) {
                forward_->set_position(parentWidget->get().size() -
                                       Vec2I(SCROLL_AREA_BORDER, SCROLL_BUTTON_STACK_SIZE));
                backward_->set_position(
                    {parentWidget->get().size()[0] - SCROLL_AREA_BORDER, SCROLL_AREA_BORDER});
                thumb_->set_position({parentWidget->get().size()[0] - SCROLL_AREA_BORDER,
                                      SCROLL_AREA_BORDER + SCROLL_BUTTON_STACK_SIZE + offsetBegin});
            } else {
                forward_->set_position(parentWidget->get().size() -
                                       Vec2I(SCROLL_AREA_BORDER, SCROLL_BUTTON_STACK_SIZE));
                backward_->set_position({parentWidget->get().size()[0] - SCROLL_AREA_BORDER, 0});
                thumb_->set_position({parentWidget->get().size()[0] - SCROLL_AREA_BORDER,
                                      SCROLL_BUTTON_STACK_SIZE + offsetBegin});
            }
            thumb_->set_size(Vec2I((*thumbSize)[0], innerSize));
        } else {
            forward_->set_position({parentWidget->get().size()[0] - SCROLL_BUTTON_STACK_SIZE, 0});
            backward_->set_position({0, 0});
            thumb_->set_position({SCROLL_BUTTON_STACK_SIZE + offsetBegin, 0});
            thumb_->set_size(Vec2I(innerSize, (*thumbSize)[1]));
        }

        for (auto child : members) {
            auto rendered = child->render(drawingArea);
            if (!rendered)
                return std::unexpected(std::move(rendered.error()));
        }
    }
    return {};
}

std::expected<Vec2I, StarException>
ScrollBar::offset_from_thumb_position(Vec2I const& thumbPosition) const {
    auto scrollArea = parentWidget ? as_ref<ScrollArea>(parentWidget->get()) : std::nullopt;
    if (!scrollArea)
        return std::unexpected(GuiException("Scroll bar has no scroll-area parent"));
    auto track = track_size();
    if (!track)
        return std::unexpected(std::move(track.error()));
    if (direction_ == GuiDirection::Vertical) {
        int scrollSpan = *track - thumb_->size()[1];
        int scrollOffset = clamp((thumbPosition[1] - SCROLL_BUTTON_STACK_SIZE), 0, scrollSpan);
        float scrollRatio = static_cast<float>(scrollOffset) / static_cast<float>(scrollSpan);
        return Vec2I{scrollArea->get().scroll_offset()[0],
                     static_cast<int>(
                         std::ceil(scrollArea->get().max_scroll_position()[1] * scrollRatio))};
    } else {
        int scrollSpan = *track - thumb_->size()[0];
        int scrollOffset = clamp((thumbPosition[0] - SCROLL_BUTTON_STACK_SIZE), 0, scrollSpan);
        float scrollRatio = static_cast<float>(scrollOffset) / static_cast<float>(scrollSpan);
        return Vec2I{static_cast<int>(
                         std::ceil(scrollArea->get().max_scroll_position()[0] * scrollRatio)),
                     scrollArea->get().scroll_offset()[1]};
    }
}

ScrollArea::ScrollArea(GuiContext& context)
    : Widget(context),
      buttonAdvance_(0),
      advanceLimiter_(std::chrono::time_point_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now() + std::chrono::microseconds(500))),
      dragActive_(false),
      horizontalScroll_(false),
      verticalScroll_(true),
      updatesChildren_(false) {}

std::expected<std::shared_ptr<ScrollArea>, StarException> ScrollArea::create(GuiContext& context) {
    auto area = std::shared_ptr<ScrollArea>(new ScrollArea(context));
    auto initialized = area->initialize_();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return area;
}

std::expected<void, StarException> ScrollArea::initialize_() {
    auto assets = context().root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto json = (*assets)->json("/interface.config:scrollArea.buttonAdvance");
    if (!json)
        return std::unexpected(std::move(json.error()));
    auto advance = json->to_int();
    if (!advance)
        return std::unexpected(std::move(advance.error()));
    buttonAdvance_ = *advance;
    auto vertical = ScrollBar::create(
        context(), GuiDirection::Vertical,
        [owner = std::weak_ptr<ScrollArea>(as<ScrollArea>(shared_from_this()))](
            Widget&) -> std::expected<void, StarException> {
            auto area = owner.lock();
            if (!area)
                return std::unexpected(
                    GuiException("Scroll area callback target no longer exists"));
            area->scroll_area_by({0, area->advance_factor_helper_()});
            return {};
        },
        [owner = std::weak_ptr<ScrollArea>(as<ScrollArea>(shared_from_this()))](
            Widget&) -> std::expected<void, StarException> {
            auto area = owner.lock();
            if (!area)
                return std::unexpected(
                    GuiException("Scroll area callback target no longer exists"));
            area->scroll_area_by({0, -area->advance_factor_helper_()});
            return {};
        });
    if (!vertical)
        return std::unexpected(std::move(vertical.error()));
    vBar_ = *vertical;
    auto horizontal = ScrollBar::create(
        context(), GuiDirection::Horizontal,
        [owner = std::weak_ptr<ScrollArea>(as<ScrollArea>(shared_from_this()))](
            Widget&) -> std::expected<void, StarException> {
            auto area = owner.lock();
            if (!area)
                return std::unexpected(
                    GuiException("Scroll area callback target no longer exists"));
            area->scroll_area_by({area->advance_factor_helper_(), 0});
            return {};
        },
        [owner = std::weak_ptr<ScrollArea>(as<ScrollArea>(shared_from_this()))](
            Widget&) -> std::expected<void, StarException> {
            auto area = owner.lock();
            if (!area)
                return std::unexpected(
                    GuiException("Scroll area callback target no longer exists"));
            area->scroll_area_by({-area->advance_factor_helper_(), 0});
            return {};
        });
    if (!horizontal)
        return std::unexpected(std::move(horizontal.error()));
    hBar_ = *horizontal;
    auto addedVertical = add_child("vScrollBar", vBar_);
    if (!addedVertical)
        return std::unexpected(std::move(addedVertical.error()));
    return add_child("hScrollBar", hBar_);
}

std::expected<void, StarException> ScrollArea::set_button_images(Json const& images) {
    auto vertical = vBar_->set_button_images(images);
    if (!vertical)
        return std::unexpected(std::move(vertical.error()));
    return hBar_->set_button_images(images);
}

std::expected<void, StarException> ScrollArea::set_thumb_images(Json const& images) {
    auto vertical = vBar_->thumb()->set_images(images);
    if (!vertical)
        return std::unexpected(std::move(vertical.error()));
    return hBar_->thumb()->set_images(images);
}

RectI ScrollArea::content_bound_rect() const {
    RectI res = RectI::null();
    for (auto child : members) {
        if (child == vBar_ || child == hBar_)  // scroll bars don't count
            continue;
        if (!child->active())  // neither do hidden members
            continue;
        res.combine(child->relative_bound_rect());
    }
    res.set_max({res.max()[0], res.max()[1] + 1});
    return res;
}

Vec2I ScrollArea::content_size() const {
    return content_bound_rect().size();
}

Vec2I ScrollArea::area_size() const {
    Vec2I s = size();
    if (horizontal_scroll())
        s[1] -= SCROLL_AREA_BORDER;
    if (vertical_scroll())
        s[0] -= SCROLL_AREA_BORDER;
    return s;
}

void ScrollArea::scroll_area_by(Vec2I const& offset) {
    scrollOffset_ += offset;
}

Vec2I ScrollArea::scroll_offset() const {
    return scrollOffset_;
}

bool ScrollArea::horizontal_scroll() const {
    return horizontalScroll_;
}

void ScrollArea::set_horizontal_scroll(bool horizontal) {
    horizontalScroll_ = horizontal;
}

bool ScrollArea::vertical_scroll() const {
    return verticalScroll_;
}

void ScrollArea::set_vertical_scroll(bool vertical) {
    verticalScroll_ = vertical;
}

std::expected<void, StarException> ScrollArea::cancel_pointer_input() {
    if (std::exchange(dragActive_, false)) {
        vBar_->thumb()->set_pressed(false);
        hBar_->thumb()->set_pressed(false);
        if (auto blurred = blur(); !blurred)
            return blurred;
    }
    return Widget::cancel_pointer_input();
}

std::expected<bool, StarException> ScrollArea::send_event(InputEvent const& event) {
    if (!visible)
        return false;

    if (dragActive_) {
        if (std::holds_alternative<MouseButtonUpEvent>(event)) {
            auto blurred = blur();
            if (!blurred)
                return std::unexpected(std::move(blurred.error()));
            dragActive_ = false;
            vBar_->thumb()->set_pressed(false);
            hBar_->thumb()->set_pressed(false);
            return true;
        } else if (std::holds_alternative<MouseMoveEvent>(event)) {
            auto thumbDragPosition =
                *context().mouse_position(event) - screen_position() - dragOffset_;
            auto offset = (dragDirection_ == GuiDirection::Vertical ? vBar_ : hBar_)
                              ->offset_from_thumb_position(thumbDragPosition);
            if (!offset)
                return std::unexpected(std::move(offset.error()));
            scrollOffset_ = *offset;
            return true;
        }
    }

    auto mousePos = context().mouse_position(event);
    if (mousePos && !in_member(*mousePos))
        return false;

    if (std::holds_alternative<MouseButtonDownEvent>(event)) {
        if (vBar_->thumb()->in_member(*mousePos)) {
            auto focused = focus();
            if (!focused)
                return std::unexpected(std::move(focused.error()));
            dragOffset_ = *mousePos - screen_position() - vBar_->thumb()->position();
            dragDirection_ = GuiDirection::Vertical;
            dragActive_ = true;
            vBar_->thumb()->set_pressed(true);
            return true;
        } else if (hBar_->thumb()->in_member(*mousePos)) {
            auto focused = focus();
            if (!focused)
                return std::unexpected(std::move(focused.error()));
            dragOffset_ = *mousePos - screen_position() - hBar_->thumb()->position();
            dragDirection_ = GuiDirection::Horizontal;
            dragActive_ = true;
            hBar_->thumb()->set_pressed(true);
            return true;
        }
    }

    auto handled = Widget::send_event(event);
    if (!handled)
        return std::unexpected(std::move(handled.error()));
    if (*handled)
        return true;

    if (std::holds_alternative<MouseWheelEvent>(event)) {
        auto const& mouseWheel = std::get<MouseWheelEvent>(event);
        if (mouseWheel.mouseWheel == MouseWheel::Up)
            scroll_area_by({0, buttonAdvance_ * 3});
        else
            scroll_area_by({0, -buttonAdvance_ * 3});
        return true;
    }

    return true;
}

std::expected<void, StarException> ScrollArea::update(float dt) {
    if (updatesChildren_) {
        auto updated = Widget::update(dt);
        if (!updated)
            return std::unexpected(std::move(updated.error()));
    }
    if (!visible)
        return {};

    auto maxScroll = max_scroll_position();

    // keep vertical scroll bars same distance from the *top* on resize
    if (verticalScroll_ && maxScroll != lastMaxScroll_)
        scrollOffset_ += (maxScroll - lastMaxScroll_);

    scrollOffset_ = scrollOffset_.piecewise_clamp(Vec2I(), maxScroll);
    lastMaxScroll_ = maxScroll;
    return {};
}

Vec2I ScrollArea::max_scroll_position() const {
    return Vec2I().piecewise_max(content_size() - size());
}

std::expected<void, StarException> ScrollArea::draw_children() {
    RectI innerDrawingArea = drawingArea;

    if (horizontal_scroll())
        innerDrawingArea.set_y_min(SCROLL_AREA_BORDER);
    if (vertical_scroll())
        innerDrawingArea.set_x_max(innerDrawingArea.x_max() - SCROLL_AREA_BORDER);

    auto contentBoundRect = ScrollArea::content_bound_rect();
    auto contentOffset = contentBoundRect.min();
    auto contentSize = contentBoundRect.size();

    auto offset = contentOffset + scroll_offset();

    auto areaSize = ScrollArea::area_size();

    if (contentSize[1] < areaSize[1])
        offset[1] = offset[1] - (areaSize[1] - contentSize[1]);

    for (auto child : members) {
        if (child == vBar_ || child == hBar_)
            continue;
        child->set_drawing_offset(-offset);
        auto rendered = child->render(innerDrawingArea);
        if (!rendered)
            return std::unexpected(std::move(rendered.error()));
    }

    if (horizontalScroll_) {
        auto rendered = hBar_->render(drawingArea);
        if (!rendered)
            return std::unexpected(std::move(rendered.error()));
    }
    if (verticalScroll_)
        return vBar_->render(drawingArea);
    return {};
}

int ScrollArea::advance_factor_helper_() {
    auto t = std::chrono::time_point_cast<std::chrono::milliseconds>(
                 std::chrono::steady_clock::now() + std::chrono::microseconds(500)) -
             advanceLimiter_;
    advanceLimiter_ = std::chrono::time_point_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() + std::chrono::microseconds(500));
    if ((t > SCROLL_ADVANCE_TIMER) || (t < std::chrono::milliseconds::zero()))
        t = SCROLL_ADVANCE_TIMER;
    return static_cast<int>(
        std::ceil((buttonAdvance_ * t.count()) / static_cast<float>(SCROLL_ADVANCE_TIMER.count())));
}

void ScrollArea::set_updates_children(bool slop) {
    updatesChildren_ = slop;
}

}  // namespace Star
