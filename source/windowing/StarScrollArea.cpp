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
import star.scroll_area;

namespace Star {
namespace {
constexpr int SCROLL_AREA_BORDER = 9;
constexpr int SCROLL_BUTTON_STACK_SIZE = 6;
constexpr int SCROLL_THUMB_OVERHEAD = 2 * 3;
constexpr int SCROLL_BAR_TRACK_OVERHEAD = 2 * SCROLL_BUTTON_STACK_SIZE + SCROLL_THUMB_OVERHEAD;

Vec2I scroll_limit(Vec2I const& content, Vec2I const& size) {
    // Lua's getMaxScrollPosition measures against the full widget, not the inset viewport.
    return (content - size).piecewise_max(Vec2I{});
}

int scale_ceil(int length, int value, int total) {
    return static_cast<int>((std::int64_t{length} * value + total - 1) / total);
}

struct ThumbGeometry {
    int origin;
    int extent;
    int travel;
    int maximum;
    int offset;

    int position() const {
        return origin + (maximum ? scale_ceil(travel, offset, maximum) : 0);
    }

    int offset_from_position(std::int64_t target) const {
        // Several content offsets can share a pixel. Keep the exact one on a stationary drag.
        if (!travel || target == position())
            return offset;
        auto distance = std::clamp<std::int64_t>(target - origin, 0, travel);
        // Floor is the inverse of the upward rounding used to position the thumb.
        return static_cast<int>(distance * maximum / travel);
    }
};

ThumbGeometry thumb_geometry(ScrollArea const& area, GuiDirection direction, Vec2I const& size) {
    auto const axis = direction_axis(direction);
    int const inset = direction == GuiDirection::Vertical && area.horizontal_scroll()
                          ? SCROLL_AREA_BORDER
                          : 0;
    int const track = std::max(0, size[axis] - inset - SCROLL_BAR_TRACK_OVERHEAD);
    // A child or the other bar may have changed the content during its render callback.
    auto const content = area.content_size();
    int const viewport = area.area_size()[axis];
    int const inner = content[axis] <= viewport ? track : scale_ceil(track, viewport, content[axis]);
    int const maximum = scroll_limit(content, size)[axis];
    return {inset + SCROLL_BUTTON_STACK_SIZE, inner + SCROLL_THUMB_OVERHEAD, track - inner,
            maximum, std::clamp(area.scroll_offset()[axis], 0, maximum)};
}

std::expected<std::reference_wrapper<Json const>, StarException>
direction_images(Json const& images, GuiDirection direction) {
    auto name = enum_name<GUI_DIRECTION_NAMES>(direction);
    if (!name)
        return std::unexpected(std::move(name.error()));
    return json_detail::require_field(images, *name);
}
}  // namespace

ScrollThumb::ScrollThumb(GuiContext& context, GuiDirection direction)
    : Widget(context),
      direction_(direction) {}

std::expected<std::shared_ptr<ScrollThumb>, StarException>
ScrollThumb::create(GuiContext& context, GuiDirection direction, Json const& images) {
    auto thumb = std::shared_ptr<ScrollThumb>(new ScrollThumb(context, direction));
    auto configured = thumb->set_images(images);
    if (!configured)
        return std::unexpected(std::move(configured.error()));
    return thumb;
}

std::expected<void, StarException> ScrollThumb::set_images(Json const& images) {
    auto direction = direction_images(images, direction_);
    if (!direction)
        return std::unexpected(std::move(direction.error()));
    ImageStretchSet base{}, hover{}, pressed{};
    for (auto entry : {std::pair{std::string_view("base"), std::ref(base)},
                       std::pair{std::string_view("hover"), std::ref(hover)},
                       std::pair{std::string_view("pressed"), std::ref(pressed)}}) {
        auto state = json_detail::require_field(direction->get(), entry.first);
        if (!state)
            return std::unexpected(std::move(state.error()));
        auto begin = json_detail::string_field(state->get(), "begin");
        if (!begin)
            return std::unexpected(std::move(begin.error()));
        auto end = json_detail::string_field(state->get(), "end");
        if (!end)
            return std::unexpected(std::move(end.error()));
        auto inner = json_detail::string_field(state->get(), "inner");
        if (!inner)
            return std::unexpected(std::move(inner.error()));
        auto& set = entry.second.get();
        set.begin = AssetPath(begin->get());
        set.end = AssetPath(end->get());
        set.inner = AssetPath(inner->get());
    }
    baseThumb_ = std::move(base);
    hoverThumb_ = std::move(hover);
    pressedThumb_ = std::move(pressed);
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
    auto const& workingSet = is_pressed() ? pressedThumb_ : is_hovered() ? hoverThumb_ : baseThumb_;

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
ScrollBar::create(GuiContext& context, GuiDirection direction, Json const& config,
                  ButtonWidget::Defaults& defaults, WidgetCallbackFunc forward,
                  WidgetCallbackFunc backward) {
    auto bar = std::shared_ptr<ScrollBar>(new ScrollBar(context, direction));
    auto makeArrow = [&](WidgetCallbackFunc callback)
        -> std::expected<std::shared_ptr<ButtonWidget>, StarException> {
        auto button = ButtonWidget::create(context, defaults);
        if (!button)
            return std::unexpected(std::move(button.error()));
        (*button)->set_callback(std::move(callback));
        (*button)->set_sustain_callback_on_down_hold(true);
        (*button)->set_pressed_offset({0, 0});
        return button;
    };
    auto forwardButton = makeArrow(std::move(forward));
    if (!forwardButton)
        return std::unexpected(std::move(forwardButton.error()));
    bar->forward_ = std::move(*forwardButton);
    auto backwardButton = makeArrow(std::move(backward));
    if (!backwardButton)
        return std::unexpected(std::move(backwardButton.error()));
    bar->backward_ = std::move(*backwardButton);
    auto thumbs = config.get("thumbs");
    if (!thumbs)
        return std::unexpected(std::move(thumbs.error()));
    auto thumb = ScrollThumb::create(context, direction, *thumbs);
    if (!thumb)
        return std::unexpected(std::move(thumb.error()));
    bar->thumb_ = std::move(*thumb);
    auto images = config.get("buttons");
    if (!images)
        return std::unexpected(std::move(images.error()));
    if (auto configured = bar->set_button_images(*images, defaults); !configured)
        return std::unexpected(std::move(configured.error()));
    if (auto added = bar->add_child("thumb", bar->thumb_); !added)
        return std::unexpected(std::move(added.error()));
    if (auto added = bar->add_child("forward", bar->forward_); !added)
        return std::unexpected(std::move(added.error()));
    if (auto added = bar->add_child("backward", bar->backward_); !added)
        return std::unexpected(std::move(added.error()));
    return bar;
}

std::expected<void, StarException> ScrollBar::set_button_images(Json const& images,
                                                               ButtonWidget::Defaults& defaults) {
    auto direction = direction_images(images, direction_);
    if (!direction)
        return std::unexpected(std::move(direction.error()));
    for (auto entry : {std::pair{std::string_view("forward"), std::ref(*forward_)},
                       std::pair{std::string_view("backward"), std::ref(*backward_)}}) {
        auto state = json_detail::require_field(direction->get(), entry.first);
        if (!state)
            return std::unexpected(std::move(state.error()));
        auto base = state->get().get_string("base");
        if (!base)
            return std::unexpected(std::move(base.error()));
        auto hover = state->get().get_string("hover");
        if (!hover)
            return std::unexpected(std::move(hover.error()));
        auto pressed = state->get().get_string("pressed");
        if (!pressed)
            return std::unexpected(std::move(pressed.error()));
        auto configured = entry.second.get().set_images(
            {std::move(*base), std::move(*hover), std::move(*pressed), {}}, {}, defaults);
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

void ScrollBar::set_enabled_(bool enabled) {
    enabled_ = enabled;
    forward_->set_enabled(enabled);
    backward_->set_enabled(enabled);
    if (!enabled) {
        thumb_->set_hovered(false);
        thumb_->set_pressed(false);
    }
}

bool ScrollBar::in_member(Vec2I const& position) const {
    return enabled_ && Widget::in_member(position);
}

std::expected<bool, StarException> ScrollBar::send_event(InputEvent const& event) {
    if (!enabled_)
        return false;
    return Widget::send_event(event);
}

ScrollThumb& ScrollBar::thumb() {
    return *thumb_;
}

ScrollThumb const& ScrollBar::thumb() const {
    return *thumb_;
}

std::expected<void, StarException> ScrollBar::draw_children(ChildTraversal& children) {
    if (!parentWidget)
        return {};
    auto area = as_ref<ScrollArea>(parentWidget->get());
    if (!area)
        return std::unexpected(GuiException("Scroll bar has a non-scroll-area parent"));
    auto thumbSize = thumb_->base_size();
    if (!thumbSize)
        return std::unexpected(std::move(thumbSize.error()));

    auto const size = area->get().size();
    auto const geometry = thumb_geometry(area->get(), direction_, size);
    if (direction_ == GuiDirection::Vertical) {
        int const x = size[0] - SCROLL_AREA_BORDER;
        forward_->set_position({x, size[1] - SCROLL_BUTTON_STACK_SIZE});
        backward_->set_position({x, geometry.origin - SCROLL_BUTTON_STACK_SIZE});
        thumb_->set_position({x, geometry.position()});
        thumb_->set_size({static_cast<int>((*thumbSize)[0]), geometry.extent});
    } else {
        forward_->set_position({size[0] - SCROLL_BUTTON_STACK_SIZE, 0});
        backward_->set_position({0, 0});
        thumb_->set_position({geometry.position(), 0});
        thumb_->set_size({geometry.extent, static_cast<int>((*thumbSize)[1])});
    }
    return Widget::draw_children(children);
}

ScrollArea::ScrollArea(GuiContext& context) : Widget(context) {}

std::expected<std::shared_ptr<ScrollArea>, StarException>
ScrollArea::create(GuiContext& context, ButtonWidget::Defaults& defaults) {
    auto assets = context.root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/interface.config:scrollArea");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto advance = config->get_int("buttonAdvance");
    if (!advance)
        return std::unexpected(std::move(advance.error()));

    auto area = std::shared_ptr<ScrollArea>(new ScrollArea(context));
    area->buttonAdvance_ = *advance;
    auto arrow = [owner = std::weak_ptr(area)](Vec2I direction) {
        return [owner, direction](Widget& widget) -> std::expected<void, StarException> {
            auto target = owner.lock();
            if (!target)
                return std::unexpected(
                    GuiException("Scroll area callback target no longer exists"));
            auto const& button = static_cast<ButtonWidget const&>(widget);
            target->scroll_area_by(target->repeat_.advance(
                direction, button.press_id(), target->buttonAdvance_, std::chrono::steady_clock::now()));
            return {};
        };
    };
    auto vertical = ScrollBar::create(context, GuiDirection::Vertical, *config, defaults,
                                      arrow({0, 1}), arrow({0, -1}));
    if (!vertical)
        return std::unexpected(std::move(vertical.error()));
    area->vBar_ = std::move(*vertical);
    auto horizontal = ScrollBar::create(context, GuiDirection::Horizontal, *config, defaults,
                                        arrow({1, 0}), arrow({-1, 0}));
    if (!horizontal)
        return std::unexpected(std::move(horizontal.error()));
    area->hBar_ = std::move(*horizontal);
    area->set_horizontal_scroll(false);
    if (auto added = area->add_child("vScrollBar", area->vBar_); !added)
        return std::unexpected(std::move(added.error()));
    if (auto added = area->add_child("hScrollBar", area->hBar_); !added)
        return std::unexpected(std::move(added.error()));
    return area;
}

std::expected<void, StarException> ScrollArea::set_button_images(Json const& images,
                                                                ButtonWidget::Defaults& defaults) {
    auto vertical = vBar_->set_button_images(images, defaults);
    if (!vertical)
        return std::unexpected(std::move(vertical.error()));
    return hBar_->set_button_images(images, defaults);
}

std::expected<void, StarException> ScrollArea::set_thumb_images(Json const& images) {
    auto vertical = vBar_->thumb().set_images(images);
    if (!vertical)
        return std::unexpected(std::move(vertical.error()));
    return hBar_->thumb().set_images(images);
}

RectI ScrollArea::content_bound_rect() const {
    RectI res = RectI::null();
    for (auto const& child : members) {
        if (child == vBar_ || child == hBar_)  // scroll bars don't count
            continue;
        if (!child->active())  // neither do hidden members
            continue;
        res.combine(child->relative_bound_rect());
    }
    if (res.is_null())
        return {};
    if (res.y_max() < std::numeric_limits<int>::max())
        res.set_y_max(res.y_max() + 1);
    return res;
}

Vec2I ScrollArea::content_size() const {
    return content_bound_rect().size();
}

Vec2I ScrollArea::area_size() const {
    auto const extent = size().piecewise_max(Vec2I{});
    auto const border = Vec2I{vertical_scroll() ? SCROLL_AREA_BORDER : 0,
                              horizontal_scroll() ? SCROLL_AREA_BORDER : 0};
    return (extent - border).piecewise_max(Vec2I{});
}

void ScrollArea::scroll_area_by(Vec2I const& offset) {
    scrollOffset_ += offset;
}

Vec2I ScrollArea::scroll_offset() const {
    return scrollOffset_;
}

bool ScrollArea::horizontal_scroll() const {
    return hBar_->enabled_;
}

void ScrollArea::set_horizontal_scroll(bool horizontal) {
    hBar_->set_enabled_(horizontal);
}

bool ScrollArea::vertical_scroll() const {
    return vBar_->enabled_;
}

void ScrollArea::set_vertical_scroll(bool vertical) {
    vBar_->set_enabled_(vertical);
}

std::expected<void, StarException> ScrollArea::end_drag_() {
    if (!dragDirection_)
        return {};
    (*dragDirection_ == GuiDirection::Vertical ? vBar_ : hBar_)->thumb().set_pressed(false);
    dragDirection_.reset();
    return blur();
}

std::expected<void, StarException> ScrollArea::cancel_pointer_input() {
    repeat_ = {};
    if (auto ended = end_drag_(); !ended)
        return ended;
    return Widget::cancel_pointer_input();
}

std::expected<bool, StarException> ScrollArea::send_event(InputEvent const& event) {
    if (!visible)
        return false;

    auto const mousePos = context().mouse_position(event);
    bool const move = std::holds_alternative<MouseMoveEvent>(event);
    bool const down = std::holds_alternative<MouseButtonDownEvent>(event);
    bool const up = std::holds_alternative<MouseButtonUpEvent>(event);
    auto const wheel = std::get_if<MouseWheelEvent>(&event);
    if (dragDirection_) {
        auto& bar = *(*dragDirection_ == GuiDirection::Vertical ? vBar_ : hBar_);
        if (up || !bar.active() || !bar.thumb().is_pressed()) {
            if (auto ended = end_drag_(); !ended)
                return std::unexpected(std::move(ended.error()));
            if (up)
                return true;
        } else if (move && mousePos) {
            auto const axis = direction_axis(*dragDirection_);
            auto const target = std::int64_t{(*mousePos)[axis]} - bar.screen_position()[axis] -
                                dragOffset_;
            auto const geometry = thumb_geometry(*this, *dragDirection_, size());
            scrollOffset_[axis] = geometry.offset_from_position(target);
            return true;
        }
    }

    if (!mousePos && (move || down || up || wheel))
        return false;
    if (mousePos && !in_member(*mousePos))
        return false;

    if (down && !dragDirection_) {
        for (auto direction : {GuiDirection::Vertical, GuiDirection::Horizontal}) {
            auto& bar = *(direction == GuiDirection::Vertical ? vBar_ : hBar_);
            if (!bar.enabled_ || !bar.active() || !bar.thumb().in_member(*mousePos))
                continue;
            if (auto focused = focus(); !focused)
                return std::unexpected(std::move(focused.error()));
            auto const axis = direction_axis(direction);
            dragOffset_ = (*mousePos)[axis] - bar.thumb().screen_position()[axis];
            dragDirection_ = direction;
            bar.thumb().set_pressed(true);
            return true;
        }
    }

    auto handled = Widget::send_event(event);
    if (!handled)
        return std::unexpected(std::move(handled.error()));
    if (*handled)
        return true;

    if (wheel) {
        if (!vertical_scroll())
            return false;
        scroll_area_by({0, buttonAdvance_ * (wheel->mouseWheel == MouseWheel::Up ? 3 : -3)});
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
    if (vertical_scroll())
        scrollOffset_[1] += maxScroll[1] - lastMaxScroll_[1];

    scrollOffset_ = scrollOffset_.piecewise_clamp(Vec2I(), maxScroll);
    lastMaxScroll_ = maxScroll;
    return {};
}

Vec2I ScrollArea::max_scroll_position() const {
    return scroll_limit(content_size(), size());
}

std::expected<void, StarException> ScrollArea::draw_children(ChildTraversal& children) {
    auto const areaSize = area_size();
    auto const origin = screen_position() + Vec2I{0, horizontal_scroll() ? SCROLL_AREA_BORDER : 0};
    auto const innerDrawingArea = drawingArea.limited(RectI::with_size(origin, areaSize));
    auto const bounds = content_bound_rect();
    auto offset = bounds.min() + scroll_offset();
    offset[1] -= std::max(0, areaSize[1] - bounds.size()[1]);

    while (auto child = children.next()) {
        auto& widget = child->get();
        if (std::addressof(widget) == vBar_.get() || std::addressof(widget) == hBar_.get())
            continue;
        widget.set_drawing_offset(-offset);
        auto rendered = widget.render(innerDrawingArea);
        if (!rendered)
            return std::unexpected(std::move(rendered.error()));
    }

    auto attached = [&](ScrollBar const& bar) {
        auto parent = bar.parent();
        return parent && std::addressof(parent->get()) == this && render_active_();
    };
    if (horizontal_scroll() && attached(*hBar_)) {
        auto rendered = hBar_->render(drawingArea);
        if (!rendered)
            return std::unexpected(std::move(rendered.error()));
    }
    if (vertical_scroll() && attached(*vBar_))
        return vBar_->render(drawingArea);
    return {};
}

Vec2I ScrollArea::ButtonRepeat::advance(Vec2I direction, std::uint32_t pressId, int step,
                                       std::chrono::steady_clock::time_point now) {
    auto const previous = std::exchange(last_, now);
    // The first callback can be the release itself. A new press ID also covers
    // re-entry after mouse-out or a cancellation delivered directly to the arrow.
    if (direction != direction_ || pressId != pressId_) {
        direction_ = direction;
        pressId_ = pressId;
        remainder_ = 0;
        return direction * step;
    }

    constexpr std::chrono::nanoseconds PERIOD = std::chrono::milliseconds(100);
    auto const elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(now - previous);
    auto const distance = std::min(elapsed, PERIOD).count() * step + remainder_;
    remainder_ = static_cast<int>(distance % PERIOD.count());
    return direction * static_cast<int>(distance / PERIOD.count());
}

void ScrollArea::set_updates_children(bool slop) {
    updatesChildren_ = slop;
}

}  // namespace Star
