import std;
import star.text_formatter;
import star.json;
import star.vector;
import star.casting;
import star.input_event;
import star.list;
import star.rect;
import star.string_view;
import star.format;
import star.string;
import star.map;
import star.gui_context;
import star.widget;
import star.pane;

import star.label_widget;

namespace Star {

Widget::Widget(GuiContext& context) : widgetContext(context) {}

Widget::~Widget() {
    remove_all_children();
}

std::expected<void, StarException> Widget::update(float dt) {
    if (members.empty())
        return {};

    ChildTraversal children(*this);
    while (auto child = children.next()) {
        if (auto result = child->get().update(dt); !result)
            return result;
    }
    return {};
}

GuiContext& Widget::context() const {
    return widgetContext;
}

thread_local constinit Widget::ChildTraversal::Link Widget::ChildTraversal::gActive;

Widget::ChildTraversal::ChildTraversal(Widget& widget, bool reverse) noexcept
    : previous_(gActive),
      widget_(widget),
      reverse_(reverse) {
    // Children are owned by the tree until detached. A standalone root has no such owner.
    if (!widget.parentWidget)
        owner_ = widget.weak_from_this().lock();
    gActive = std::ref(*this);
}

Widget::ChildTraversal::~ChildTraversal() {
    gActive = previous_;
}

std::optional<std::reference_wrapper<Widget>> Widget::ChildTraversal::next() {
    if (stopped_)
        return {};
    if (!snapshot_) {
        auto const& children = widget_.members;
        if (visited_ == children.size())
            return {};
        auto const index = reverse_ ? children.size() - 1 - visited_ : visited_;
        ++visited_;
        return *children[index];
    }
    while (visited_ < snapshot_->size()) {
        auto const index = reverse_ ? snapshot_->size() - 1 - visited_ : visited_;
        ++visited_;
        auto const& child = (*snapshot_)[index];
        if (child.current())
            return *child.widget;
    }
    return {};
}

std::shared_ptr<Widget> const& Widget::ChildTraversal::current_child() const {
    if (snapshot_)
        return (*snapshot_)[reverse_ ? snapshot_->size() - visited_ : visited_ - 1].widget;
    auto const& children = widget_.members;
    return children[reverse_ ? children.size() - visited_ : visited_ - 1];
}

std::optional<std::size_t> Widget::ChildTraversal::current_index() const {
    if (stopped_)
        return {};
    auto const& children = widget_.members;
    if (!snapshot_)
        return reverse_ ? children.size() - visited_ : visited_ - 1;
    auto const& child = (*snapshot_)[reverse_ ? snapshot_->size() - visited_ : visited_ - 1];
    if (!child.current())
        return {};
    auto current = std::ranges::find(children, child.widget);
    if (current == children.end())
        return {};
    return current - children.begin();
}

bool Widget::ChildTraversal::skip_to(std::size_t index) noexcept {
    if (snapshot_ || stopped_ || reverse_ || index < visited_ || index > widget_.members.size())
        return false;
    visited_ = index;
    return true;
}

void Widget::changing_children_() {
    childStructureChanged = true;
    childGeometryChanged = true;
    // A callback can re-enter dispatch. Preserve each in-progress walk, not just the inner one.
    for (auto link = ChildTraversal::gActive; link; link = link->get().previous_) {
        auto& walk = link->get();
        if (&walk.widget_ != this || !walk.visited_ || walk.snapshot_)
            continue;
        auto& snapshot = walk.snapshot_.emplace();
        // Retain the current child across its callback and only the unvisited tail.
        auto const done = walk.visited_ - 1;
        auto const remaining = members.size() - done;
        auto const first = walk.reverse_ ? 0 : done;
        snapshot.reserve(remaining);
        for (auto i = first; i < first + remaining; ++i)
            snapshot.push_back({members[i], members[i]->attachment_});
        walk.visited_ = 1;
    }
}

void Widget::stop_traversals_() noexcept {
    for (auto link = ChildTraversal::gActive; link; link = link->get().previous_) {
        auto& walk = link->get();
        if (&walk.widget_ == this) {
            // A title icon or directly rendered child need not be in a parent's snapshot.
            if (!walk.owner_)
                walk.owner_ = weak_from_this().lock();
            walk.stopped_ = true;
        } else {
            for (auto parent = walk.widget_.parentWidget; parent;
                 parent = parent->get().parentWidget) {
                if (&parent->get() == this) {
                    walk.stopped_ = true;
                    break;
                }
            }
        }
    }
}

bool Widget::render_active_() const noexcept {
    return visible && !ChildTraversal::gActive->get().stopped_;
}

std::expected<void, StarException> Widget::render(RectI const& region) {
    if (!visible)
        return {};

    auto drawRegion = setup_draw_region(region);
    if (!drawRegion)
        return std::unexpected(std::move(drawRegion.error()));
    if (!*drawRegion)
        return {};

    ChildTraversal children(*this, false);
    auto rendered = render_impl();
    if (!rendered || !render_active_())
        return rendered;
    return draw_children(children);
}

std::expected<void, StarException> Widget::render_impl() {
    return {};
}

std::expected<void, StarException> Widget::draw_children(ChildTraversal& children) {
    while (auto child = children.next()) {
        auto result = child->get().render(drawingArea);
        if (!result)
            return std::unexpected(std::move(result.error()));
    }
    return {};
}

Vec2I Widget::position() const {
    return localPosition + drawingOffset;
}

Vec2I Widget::relative_position() const {
    return localPosition;
}

std::expected<bool, StarException> Widget::setup_draw_region(RectI const& region) {
    RectI scissorRect;
    if (doScissor) {
        scissorRect = get_scissor_rect();
    } else {
        scissorRect = no_scissor();
    }
    drawingArea = scissorRect.limited(region);
    if (drawingArea.is_empty())
        return false;

    auto scissor = widgetContext.set_interface_scissor_rect(drawingArea);
    if (!scissor)
        return std::unexpected(std::move(scissor.error()));
    return true;
}

Vec2I Widget::drawing_offset() const {
    return drawingOffset;
}

void Widget::set_drawing_offset(Vec2I const& offset) {
    if (drawingOffset != offset) {
        drawingOffset = offset;
        geometry_changed();
    }
}

RectI Widget::get_scissor_rect() const {
    return screen_bound_rect();
}

RectI Widget::no_scissor() const {
    return RectI::inf();
}

void Widget::disable_scissoring() {
    if (std::exchange(doScissor, false))
        geometry_changed();
}

void Widget::enable_scissoring() {
    if (!std::exchange(doScissor, true))
        geometry_changed();
}

void Widget::set_position(Vec2I const& position) {
    if (parentWidget && localPosition != position)
        parentWidget->get().childPositionChanged = true;
    localPosition = position;
}

Vec2I Widget::size() const {
    return widgetSize;
}

void Widget::set_size(Vec2I const& size) {
    if (widgetSize != size) {
        widgetSize = size;
        geometry_changed();
    }
}

RectI Widget::local_bound_rect() const {
    return RectI::with_size({}, size());
}

RectI Widget::relative_bound_rect() const {
    return local_bound_rect().translated(relative_position());
}

RectI Widget::screen_bound_rect() const {
    return local_bound_rect().translated(screen_position());
}

void Widget::determine_size_from_children() {
    Vec2I max;

    for (auto& child : members) {
        Vec2I childMax = child->position() + child->size();
        max = max.piecewise_max(childMax);
    }

    set_size(max);
}

void Widget::mark_as_container() {
    container = true;
}

std::expected<Widget::KeyboardCapturer, StarException> Widget::keyboard_capturer() const {
    if (!active())
        return {};
    return active_capturer_();
}

std::expected<Widget::KeyboardCapturer, StarException> Widget::active_capturer_() const {
    for (auto const& member : members) {
        if (!member->active())
            continue;
        auto mode = member->keyboard_capture_mode();
        if (!mode)
            return std::unexpected(std::move(mode.error()));
        if (*mode != KeyboardCaptureMode::None)
            return KeyboardCapturer{member, *mode};
        if (!member->members.empty()) {
            auto capturer = member->active_capturer_();
            if (!capturer || capturer->widget)
                return capturer;
        }
    }
    return {};
}

std::expected<KeyboardCaptureMode, StarException> Widget::keyboard_capture_mode() const {
    return KeyboardCaptureMode::None;
}

std::expected<std::optional<std::pair<RectI, int>>, StarException>
Widget::keyboard_capture_area() const {
    return {};
}

void Widget::set_data(Json const& data) {
    widgetData = data;
}

Json const& Widget::data() {
    return widgetData;
}

Vec2I Widget::screen_position() const {
    if (parentWidget) {
        return parentWidget->get().screen_position() + position();
    } else {
        return position();
    }
}

bool Widget::in_member(Vec2I const& position) const {
    if (!visible)
        return false;

    if (mouseTransparent)
        return false;

    if (!drawingArea.is_null() && !drawingArea.contains(position))
        return false;

    if (container) {
        for (auto const& child : members)
            if (child->in_member(position))
                return true;
    } else {
        return screen_bound_rect().contains(position);
    }

    return false;
}

std::expected<bool, StarException> Widget::dispatch_child_event_(Widget& child,
                                                                 InputEvent const& event) {
    // An ancestor can decline an event without forwarding it to its focused descendant.
    if (child.focused) {
        if (auto pane = child.window(); pane && pane->get().focusWidget_.get() == &child)
            pane->get().focusReceived_ = true;
    }
    return child.send_event(event);
}

std::expected<bool, StarException> Widget::send_event(InputEvent const& event) {
    if (!visible || members.empty())
        return false;

    ChildTraversal children(*this, true);
    while (auto child = children.next()) {
        auto handled = dispatch_child_event_(child->get(), event);
        if (!handled)
            return std::unexpected(std::move(handled.error()));
        if (*handled)
            return true;
    }

    return false;
}

std::expected<void, StarException> Widget::cancel_pointer_input() {
    if (members.empty())
        return {};
    ChildTraversal children(*this, false);
    while (auto child = children.next()) {
        if (auto reset = child->get().cancel_pointer_input(); !reset)
            return reset;
    }
    return {};
}

std::expected<void, StarException> Widget::mouse_over() {
    return {};
}

std::expected<void, StarException> Widget::mouse_out() {
    return {};
}

std::expected<void, StarException> Widget::mouse_return_still_down() {
    return {};
}

void Widget::set_mouse_transparent(bool transparent) {
    mouseTransparent = transparent;
}

bool Widget::mouse_transparent() {
    return mouseTransparent;
}

std::optional<std::reference_wrapper<Widget>> Widget::parent() const {
    return parentWidget;
}

void Widget::set_parent(std::optional<std::reference_wrapper<Widget>> parent) {
    if (parentWidget && (!parent || &parent->get() != &parentWidget->get())) {
        stop_traversals_();
        ++attachment_;
        if (auto pane = parentWidget->get().window())
            pane->get().detach_input_(*this);
    }
    parentWidget = parent;
}

std::expected<void, StarException> Widget::show() {
    if (!std::exchange(visible, true))
        geometry_changed();
    return {};
}

std::expected<void, StarException> Widget::hide() {
    if (visible)
        stop_traversals_();
    if (std::exchange(visible, false))
        geometry_changed();
    return {};
}

bool Widget::visibility() const {
    return visible;
}

std::expected<void, StarException> Widget::toggle_visibility() {
    return set_visibility(!visible);
}

std::expected<void, StarException> Widget::set_visibility(bool visibility) {
    return visibility ? show() : hide();
}

bool Widget::active() const {
    return visible;
}

bool Widget::interactive() const {
    return true;
}

std::expected<bool, StarException> Widget::has_focus() const {
    return focused;
}

std::expected<void, StarException> Widget::focus() {
    if (auto pane = window())
        return pane->get().set_focus(*this);
    focused = true;
    return {};
}

std::expected<void, StarException> Widget::blur() {
    if (auto pane = window())
        pane->get().remove_focus(*this);
    if (focused)
        reset_focus_state_();
    return {};
}

std::expected<unsigned, StarException> Widget::window_height() const {
    return context().window_height();
}

std::expected<unsigned, StarException> Widget::window_width() const {
    return context().window_width();
}

std::expected<Vec2I, StarException> Widget::window_size() const {
    auto size = context().window_size();
    if (!size)
        return std::unexpected(std::move(size.error()));
    return Vec2I(*size);
}

std::optional<std::reference_wrapper<Pane>> Widget::window() {
    if (parentWidget)
        return parentWidget->get().window();
    return std::nullopt;
}

std::optional<std::reference_wrapper<Pane const>> Widget::window() const {
    if (parentWidget)
        return std::as_const(parentWidget->get()).window();
    return std::nullopt;
}

std::expected<void, StarException> Widget::add_child(String const& name,
                                                     std::shared_ptr<Widget> member) {
    return attach_(name, std::move(member), members.size());
}

std::expected<void, StarException>
Widget::add_child_at(String const& name, std::shared_ptr<Widget> member, std::size_t at) {
    return attach_(name, std::move(member), at);
}

std::expected<void, StarException> Widget::check_attachment_(Widget const& child) const {
    for (auto node = std::optional{std::cref(*this)}; node; node = node->get().parentWidget)
        if (&node->get() == &child)
            return std::unexpected(GuiException("Cannot attach a widget to its own subtree"));
    return {};
}

std::expected<void, StarException> Widget::check_name_(String const& name,
                                                       Widget const& child) const {
    if (auto existing = memberHash.find_ref(name); existing && existing->get().get() != &child)
        return std::unexpected(GuiException::format("Duplicate child widget '{}'", name));
    return {};
}

std::expected<void, StarException> Widget::attach_(String const& name,
                                                   std::shared_ptr<Widget> member, std::size_t at) {
    if (!member)
        return std::unexpected(GuiException("Cannot attach a null widget"));
    if (auto valid = check_attachment_(*member); !valid)
        return valid;
    if (auto valid = check_name_(name, *member); !valid)
        return valid;
    if (at > members.size())
        return std::unexpected(GuiException("Attempted to insert item after the end of the list."));
    if (auto previous = member->parent()) {
        if (std::addressof(previous->get()) == this) {
            for (std::size_t i = 0; i < at; ++i) {
                if (members[i] == member) {
                    --at;
                    break;
                }
            }
        }
        if (!previous->get().remove_child(*member))
            return std::unexpected(GuiException("Cannot detach widget from previous parent"));
    }

    changing_children_();
    member->widgetName = name;
    member->set_parent(std::ref(*this));
    memberHash[name] = member;
    if (at == members.size())
        members.push_back(std::move(member));
    else
        members.insert(members.begin() + at, std::move(member));
    return {};
}

bool Widget::remove_child(Widget& member) {
    if (member.parentWidget && &member.parentWidget->get() == this)
        return Widget::remove_child(member.name());
    for (auto const& child : members)
        if (child->remove_child(member))
            return true;
    return false;
}

bool Widget::remove_child(String const& name) {
    auto child = memberHash.find_ref(name);
    if (!child)
        return false;
    auto it = std::ranges::find(members, child->get());
    return Widget::remove_child_at(it - members.begin());
}

bool Widget::remove_child_at(std::size_t at) {
    if (at >= members.size())
        return false;

    changing_children_();
    memberHash.erase(members[at]->name());

    members[at]->set_parent(std::nullopt);
    members.erase(members.begin() + at);
    return true;
}

void Widget::remove_all_children() {
    if (members.empty())
        return;
    changing_children_();
    for (auto const& child : members)
        child->set_parent(std::nullopt);

    members.clear();
    memberHash.clear();
}

std::expected<bool, StarException> Widget::contains_child(String const& name) {
    auto child = fetch_child(name);
    if (!child)
        return std::unexpected(std::move(child.error()));
    return static_cast<bool>(*child);
}

std::expected<std::shared_ptr<Widget>, StarException> Widget::fetch_child(String const& name) {
    return lookup_(name.utf8(), false);
}

std::expected<std::shared_ptr<Widget>, StarException> Widget::find_child(String const& name) {
    return lookup_(name.utf8(), true);
}

std::expected<std::shared_ptr<Widget>, StarException> Widget::lookup_(std::string_view path,
                                                                      bool recursive) const {
    auto rest = path;
    auto node = std::cref(*this);
    for (;;) {
        auto const dot = rest.find('.');
        auto const part = rest.substr(0, dot);
        // As before, validate only the components reached before a miss.
        if (auto length = StringView(part).size(); !length)
            return std::unexpected(std::move(length.error()));
        auto child = node.get().memberHash.find_ref(part);
        if (!child)
            break;
        if (dot == std::string_view::npos)
            return child->get();
        node = std::cref(*child->get());
        rest.remove_prefix(dot + 1);
    }
    if (recursive) {
        for (auto const& child : members) {
            if (child->members.empty())
                continue;
            auto found = child->lookup_(path, true);
            if (!found || *found)
                return found;
        }
    }
    return std::shared_ptr<Widget>{};
}

std::shared_ptr<Widget> Widget::child_ptr(Widget const& child) const {
    auto current = std::cref(child);
    std::shared_ptr<Widget> result;
    while (auto parent = current.get().parentWidget) {
        auto& owner = parent->get();
        auto match = owner.memberHash.find_ref(current.get().name());
        if (!match || match->get().get() != &current.get())
            return {};
        if (!result)
            result = match->get();
        if (&owner == this)
            return result;
        current = std::cref(owner);
    }
    return {};
}

std::shared_ptr<Widget> Widget::get_child_at(Vec2I const& pos) {
    for (auto const& child : std::views::reverse(members)) {
        if (!child->in_member(pos))
            continue;
        // Keep only the hit alive across the virtual lookup, which can detach it.
        auto hit = child;
        if (auto nested = hit->get_child_at(pos))
            return nested;
        return hit;
    }

    return {};
}

std::size_t Widget::num_children() const {
    return members.size();
}

std::expected<std::shared_ptr<Widget>, StarException> Widget::get_child_num(std::size_t num) const {
    if (num >= members.size())
        return std::unexpected(GuiException::format("Widget child index {} is out of range", num));
    return members[num];
}

String const& Widget::name() const {
    return widgetName;
}

void Widget::append_name_(String& result) const {
    if (parentWidget) {
        parentWidget->get().append_name_(result);
        result.append(".");
    }
    result.append(name());
}

String Widget::full_name() const {
    String result;
    append_name_(result);
    return result;
}

void Widget::write_tree_(TextBuffer& buffer, int indentLevel) const {
    auto leader = String(" ") * indentLevel;
    append_text(buffer, Star::format(R"OUTPUT({}{} : {{
{}  address : {},
{}  visible : {},
{}  position : {},
{}  size : {},
{}  children : {{
)OUTPUT",
                                     leader, widgetName, leader, static_cast<void const*>(this),
                                     leader, visible ? "true" : "false", leader, localPosition,
                                     leader, widgetSize, leader));
    for (auto const& child : members)
        child->write_tree_(buffer, indentLevel + 4);
    append_text(buffer, Star::format("\n{}  }}\n{}}}\n", leader, leader));
}

std::expected<bool, StarException> Widget::set_label(String const& name, String const& value) {
    auto child = fetch_child(name);
    if (!child)
        return std::unexpected(std::move(child.error()));
    if (auto label = as<LabelWidget>(std::move(*child))) {
        auto result = label->set_text(value);
        if (!result)
            return std::unexpected(std::move(result.error()));
        return true;
    }
    return false;
}

void write_text(TextBuffer& buffer, Widget const& widget) {
    widget.write_tree_(buffer, 0);
}

}  // namespace Star
