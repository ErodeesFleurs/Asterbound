import std;
import star.format;
import star.json;
import star.vector;
import star.casting;
import star.input_event;
import star.rect;
import star.bi_map;
import star.string;
import star.asset_path;
import star.assets;
import star.content_runtime;
import star.asset_texture_group;
import star.gui_types;
import star.gui_context;
import star.widget;
import star.button_widget;
import star.pane;
import star.scroll_area;

namespace Star {
namespace {
constexpr int SCROLL_AREA_BORDER = 9;
constexpr int SCROLL_BUTTON_STACK_SIZE = 6;
constexpr int SCROLL_THUMB_OVERHEAD = 2 * 3;
constexpr int SCROLL_BAR_TRACK_OVERHEAD = 2 * SCROLL_BUTTON_STACK_SIZE + SCROLL_THUMB_OVERHEAD;

int coordinate(std::int64_t value) {
    return static_cast<int>(std::clamp<std::int64_t>(value, std::numeric_limits<int>::min(),
                                                     std::numeric_limits<int>::max()));
}

int viewport_extent(int extent, bool inset) {
    return std::max(0, std::max(0, extent) - (inset ? SCROLL_AREA_BORDER : 0));
}

Vec2I scroll_limit(Vec2I const& content, Vec2I const& size) {
    // Lua's getMaxScrollPosition measures against the full widget, not the inset viewport.
    return (content - size.piecewise_max(Vec2I{})).piecewise_max(Vec2I{});
}

Vec2I content_extent(RectI const& bounds) {
    return {coordinate(std::int64_t{bounds.x_max()} - bounds.x_min()),
            coordinate(std::int64_t{bounds.y_max()} - bounds.y_min())};
}

void scroll_input(ScrollArea& area, int axis, std::int64_t delta) {
    if (!delta)
        return;
    auto offset = area.scroll_offset();
    auto const maximum = area.max_scroll_position()[axis];
    auto const current = std::clamp(offset[axis], 0, maximum);
    offset[axis] = static_cast<int>(std::clamp<std::int64_t>(current + delta, 0, maximum));
    area.set_scroll_offset(offset);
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
    int const inset =
        direction == GuiDirection::Vertical && area.horizontal_scroll() ? SCROLL_AREA_BORDER : 0;
    int const extent = std::max(0, size[axis]);
    int const track = std::max(0, extent - inset - SCROLL_BAR_TRACK_OVERHEAD);
    // Child and arrow callbacks can resize content between the two bars.
    auto const bounds = area.content_bound_rect();
    int const content = coordinate(std::int64_t{bounds.max()[axis]} - bounds.min()[axis]);
    int const viewport =
        viewport_extent(extent, axis ? area.horizontal_scroll() : area.vertical_scroll());
    int const inner = content <= viewport ? track : scale_ceil(track, viewport, content);
    int const maximum = std::max(0, content - extent);
    return {inset + SCROLL_BUTTON_STACK_SIZE, inner + SCROLL_THUMB_OVERHEAD, track - inner, maximum,
            std::clamp(area.scroll_offset()[axis], 0, maximum)};
}

std::expected<std::reference_wrapper<Json const>, StarException>
direction_images(Json const& images, GuiDirection direction) {
    auto name = enum_name<GUI_DIRECTION_NAMES>(direction);
    if (!name)
        return std::unexpected(std::move(name.error()));
    return json_detail::require_field(images, *name);
}
}  // namespace

ScrollThumb::ScrollThumb(ConstructionKey, GuiContext& context, GuiDirection direction)
    : Widget(context),
      direction_(direction) {}

std::expected<std::shared_ptr<ScrollThumb>, StarException>
ScrollThumb::create(GuiContext& context, GuiDirection direction, Json const& images) {
    auto thumb = std::make_shared<ScrollThumb>(ConstructionKey{}, context, direction);
    auto configured = thumb->set_images_(images);
    if (!configured)
        return std::unexpected(std::move(configured.error()));
    return thumb;
}

std::expected<void, StarException> ScrollThumb::set_images_(Json const& images) {
    auto direction = direction_images(images, direction_);
    if (!direction)
        return std::unexpected(std::move(direction.error()));
    for (auto entry : {std::pair{std::string_view("base"), std::ref(baseThumb_)},
                       std::pair{std::string_view("hover"), std::ref(hoverThumb_)},
                       std::pair{std::string_view("pressed"), std::ref(pressedThumb_)}}) {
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
    auto textures = context().asset_texture_group();
    if (!textures)
        return std::unexpected(std::move(textures.error()));
    auto const revision = textures->get().revision();
    if (imageRevision_ != revision) {
        auto size = context().texture_size(baseThumb_.begin);
        if (!size)
            return std::unexpected(std::move(size.error()));
        baseSize_ = *size;
        imageRevision_ = revision;
    }
    return baseSize_;
}

void ScrollThumb::reset_pointer_state() noexcept {
    hovered_ = pressed_ = false;
}

std::expected<void, StarException> ScrollThumb::cancel_pointer_input() {
    reset_pointer_state();
    return Widget::cancel_pointer_input();
}

ScrollBar::ScrollBar(ConstructionKey, GuiContext& context, GuiDirection direction)
    : Widget(context),
      direction_(direction) {
    mark_as_container();
}

std::expected<std::shared_ptr<ScrollBar>, StarException>
ScrollBar::create(GuiContext& context, GuiDirection direction, Json const& buttons,
                  Json const& thumbs, ButtonWidget::Defaults& defaults, WidgetCallbackFunc forward,
                  WidgetCallbackFunc backward) {
    auto bar = std::make_shared<ScrollBar>(ConstructionKey{}, context, direction);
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
    auto thumb = ScrollThumb::create(context, direction, thumbs);
    if (!thumb)
        return std::unexpected(std::move(thumb.error()));
    bar->thumb_ = std::move(*thumb);
    if (auto configured = bar->set_button_images_(buttons, defaults); !configured)
        return std::unexpected(std::move(configured.error()));
    if (auto added = bar->add_child("thumb", bar->thumb_); !added)
        return std::unexpected(std::move(added.error()));
    if (auto added = bar->add_child("forward", bar->forward_); !added)
        return std::unexpected(std::move(added.error()));
    if (auto added = bar->add_child("backward", bar->backward_); !added)
        return std::unexpected(std::move(added.error()));
    return bar;
}

std::expected<void, StarException> ScrollBar::set_button_images_(Json const& images,
                                                                 ButtonWidget::Defaults& defaults) {
    auto direction = direction_images(images, direction_);
    if (!direction)
        return std::unexpected(std::move(direction.error()));
    for (auto entry : {std::pair{std::string_view("forward"), std::ref(*forward_)},
                       std::pair{std::string_view("backward"), std::ref(*backward_)}}) {
        auto state = json_detail::require_field(direction->get(), entry.first);
        if (!state)
            return std::unexpected(std::move(state.error()));
        auto base = state->get().get<String>("base");
        if (!base)
            return std::unexpected(std::move(base.error()));
        auto hover = state->get().get<String>("hover");
        if (!hover)
            return std::unexpected(std::move(hover.error()));
        auto pressed = state->get().get<String>("pressed");
        if (!pressed)
            return std::unexpected(std::move(pressed.error()));
        auto configured = entry.second.get().set_images({std::move(*base),
                                                         std::move(*hover),
                                                         std::move(*pressed),
                                                         {}},
                                                        {}, defaults);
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

    auto const size = area->get().size().piecewise_max(Vec2I{});
    auto const geometry = thumb_geometry(area->get(), direction_, size);
    auto const axis = direction_axis(direction_);
    Vec2I forward{}, backward{}, position{}, extent{};
    if (direction_ == GuiDirection::Vertical) {
        forward[0] = backward[0] = position[0] = size[0] - SCROLL_AREA_BORDER;
        backward[1] = geometry.origin - SCROLL_BUTTON_STACK_SIZE;
    }
    forward[axis] = size[axis] - SCROLL_BUTTON_STACK_SIZE;
    position[axis] = geometry.position();
    extent[axis] = geometry.extent;
    extent[1 - axis] = coordinate((*thumbSize)[1 - axis]);
    forward_->set_position_if_changed(forward);
    backward_->set_position_if_changed(backward);
    thumb_->set_position_if_changed(position);
    if (thumb_->size() != extent)
        thumb_->set_size(extent);
    return Widget::draw_children(children);
}

ScrollArea::ScrollArea(ConstructionKey, GuiContext& context) : Widget(context) {}

std::expected<std::shared_ptr<ScrollArea>, StarException>
ScrollArea::create(GuiContext& context, ButtonWidget::Defaults& defaults, Json const& overrides) {
    auto binding = context.content().pin();
    auto assets = binding.snapshot().get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/interface.config:scrollArea");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto advance = config->get<std::int64_t>("buttonAdvance");
    if (!advance)
        return std::unexpected(std::move(advance.error()));

    if (!std::in_range<int>(*advance) || *advance == std::numeric_limits<int>::min())
        return std::unexpected(GuiException("Scroll button advance out of range"));

    auto skin = [&](std::string_view key)
        -> std::expected<std::reference_wrapper<Json const>, StarException> {
        auto field = overrides.find(key);
        if (!field)
            return std::unexpected(std::move(field.error()));
        if (*field)
            return **field;
        return json_detail::require_field(*config, key);
    };
    auto buttons = skin("buttons");
    if (!buttons)
        return std::unexpected(std::move(buttons.error()));
    auto thumbs = skin("thumbs");
    if (!thumbs)
        return std::unexpected(std::move(thumbs.error()));

    auto area = std::make_shared<ScrollArea>(ConstructionKey{}, context);
    area->buttonAdvance_ = static_cast<int>(*advance);
    auto arrow = [owner = std::weak_ptr(area)](Vec2I direction) {
        return [owner, direction](Widget& widget) -> std::expected<void, StarException> {
            auto target = owner.lock();
            if (!target)
                return std::unexpected(
                    GuiException("Scroll area callback target no longer exists"));
            auto const& button = static_cast<ButtonWidget const&>(widget);
            auto const step =
                target->repeat_.advance(direction, button.press_id(), target->buttonAdvance_,
                                        std::chrono::steady_clock::now());
            int const axis = direction[0] ? 0 : 1;
            scroll_input(*target, axis, step[axis]);
            return {};
        };
    };
    auto vertical = ScrollBar::create(context, GuiDirection::Vertical, buttons->get(),
                                      thumbs->get(), defaults, arrow({0, 1}), arrow({0, -1}));
    if (!vertical)
        return std::unexpected(std::move(vertical.error()));
    area->vBar_ = std::move(*vertical);
    auto horizontal = ScrollBar::create(context, GuiDirection::Horizontal, buttons->get(),
                                        thumbs->get(), defaults, arrow({1, 0}), arrow({-1, 0}));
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
    return content_extent(content_bound_rect());
}

Vec2I ScrollArea::area_size() const {
    auto const extent = size();
    return {viewport_extent(extent[0], vertical_scroll()),
            viewport_extent(extent[1], horizontal_scroll())};
}

void ScrollArea::set_scroll_offset(Vec2I const& offset) {
    scrollOffset_ = offset;
}

void ScrollArea::scroll_area_by(Vec2I const& offset) {
    for (int axis : {0, 1})
        scrollOffset_[axis] = coordinate(std::int64_t{scrollOffset_[axis]} + offset[axis]);
}

Vec2I ScrollArea::scroll_offset() const {
    return scrollOffset_;
}

bool ScrollArea::horizontal_scroll() const {
    return hBar_->enabled_;
}

void ScrollArea::set_horizontal_scroll(bool horizontal) {
    hBar_->set_enabled_(horizontal);
    if (!horizontal && drag_ && drag_->direction == GuiDirection::Horizontal)
        end_drag_();
}

bool ScrollArea::vertical_scroll() const {
    return vBar_->enabled_;
}

void ScrollArea::set_vertical_scroll(bool vertical) {
    vBar_->set_enabled_(vertical);
    if (!vertical && drag_ && drag_->direction == GuiDirection::Vertical)
        end_drag_();
}

void ScrollArea::reset_focus_state() noexcept {
    Widget::reset_focus_state();
    if (drag_) {
        (drag_->direction == GuiDirection::Vertical ? vBar_ : hBar_)->thumb().set_pressed(false);
        drag_.reset();
    }
}

void ScrollArea::end_drag_() noexcept {
    if (auto pane = window())
        pane->get().remove_focus(*this);
    reset_focus_state();
}

std::expected<void, StarException> ScrollArea::hide() {
    if (auto cancelled = cancel_pointer_input(); !cancelled)
        return cancelled;
    return Widget::hide();
}

std::expected<void, StarException> ScrollArea::cancel_pointer_input() {
    repeat_ = {};
    if (drag_)
        end_drag_();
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
    if (!mousePos && (move || down || up || wheel))
        return false;
    if (drag_) {
        auto& bar = *(drag_->direction == GuiDirection::Vertical ? vBar_ : hBar_);
        bool const released =
            up && std::get<MouseButtonUpEvent>(event).mouseButton == MouseButton::Left;
        if (released || !bar.active() || !bar.thumb().is_pressed()) {
            end_drag_();
            if (released)
                return true;
        } else if (move) {
            auto const axis = direction_axis(drag_->direction);
            auto const target =
                std::int64_t{(*mousePos)[axis]} - bar.screen_position()[axis] - drag_->offset;
            auto const geometry = thumb_geometry(*this, drag_->direction, size());
            scrollOffset_[axis] = geometry.offset_from_position(target);
            return true;
        }
    }

    if (mousePos && !in_member(*mousePos))
        return false;

    if (down && !drag_ && std::get<MouseButtonDownEvent>(event).mouseButton == MouseButton::Left) {
        for (auto direction : {GuiDirection::Vertical, GuiDirection::Horizontal}) {
            auto& bar = *(direction == GuiDirection::Vertical ? vBar_ : hBar_);
            if (!bar.enabled_ || !bar.active() || !bar.thumb().in_member(*mousePos))
                continue;
            if (auto result = focus(); !result)
                return std::unexpected(std::move(result.error()));
            if (!focused || !visible || !bar.enabled_ || !bar.active() ||
                !bar.thumb().in_member(*mousePos))
                return false;
            auto const axis = direction_axis(direction);
            drag_ = Drag{direction,
                         std::int64_t{(*mousePos)[axis]} - bar.thumb().screen_position()[axis]};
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
        auto const delta =
            std::int64_t{buttonAdvance_} * (wheel->mouseWheel == MouseWheel::Up ? 3 : -3);
        scroll_input(*this, 1, delta);
    }

    return mousePos.has_value();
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
        scrollOffset_[1] =
            coordinate(std::int64_t{scrollOffset_[1]} + maxScroll[1] - lastMaxScroll_[1]);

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
    auto const height = std::int64_t{bounds.y_max()} - bounds.y_min();
    auto const padding = std::max<std::int64_t>(0, areaSize[1] - height);
    // A draw can precede the next update. Keep pending Lua offsets intact.
    auto const maximum = scroll_limit(content_extent(bounds), size());
    auto const scroll = scrollOffset_.piecewise_clamp(Vec2I{}, maximum);
    Vec2I const offset{coordinate(-std::int64_t{bounds.x_min()} - scroll[0]),
                       coordinate(padding - bounds.y_min() - scroll[1])};

    while (auto child = children.next()) {
        auto& widget = child->get();
        if (std::addressof(widget) == vBar_.get() || std::addressof(widget) == hBar_.get())
            continue;
        widget.set_drawing_offset(offset);
        auto rendered = widget.render(innerDrawingArea);
        if (!rendered)
            return std::unexpected(std::move(rendered.error()));
    }

    auto attached = [&](ScrollBar const& bar) {
        auto parent = bar.parent();
        return parent && std::addressof(parent->get()) == this && render_active();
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

void ScrollArea::set_updates_children(bool enabled) {
    updatesChildren_ = enabled;
}

}  // namespace Star
