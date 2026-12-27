import std;
import star.algorithm;
import star.json_extra;
import star.json;
import star.json_codec;
import star.bi_map;
import star.vector;
import star.rect;
import star.casting;
import star.input_event;
import star.color;
import star.font;
import star.list;
import star.format;
import star.fault_isolation;
import star.map;
import star.output_proxy;
import star.string;
import star.string_view;
import star.text;
import star.lua;
import star.lua_converters;
import star.item;
import star.assets;
import star.content_runtime;
import star.pane;
import star.asset_path;
import star.asset_texture_group;
import star.text_painter;
import star.mixer;
import star.gui_context;
import star.widget;
import star.widget_parsing;
import star.gui_reader;
import star.widget_lua_bindings;
import star.image_widget;
import star.random;

namespace Star {

StarException pane_local_input_error(StarException error) {
    if (!recoverable_content_error<WidgetParserException, GUIBuilderException, MapException,
                                   ColorException>(error))
        return error;
    return PaneInputException(ExceptionDiagnostic(error));
}

Vec2I pane_anchor_base(PaneAnchor anchor, Vec2I windowSize, Vec2I paneSize) {
    switch (anchor) {
        case PaneAnchor::BottomRight:
            return {windowSize[0] - paneSize[0], 0};
        case PaneAnchor::TopLeft:
            return {0, windowSize[1] - paneSize[1]};
        case PaneAnchor::TopRight:
            return windowSize - paneSize;
        case PaneAnchor::CenterTop:
            return {(windowSize[0] - paneSize[0]) / 2, windowSize[1] - paneSize[1]};
        case PaneAnchor::CenterBottom:
            return {(windowSize[0] - paneSize[0]) / 2, 0};
        case PaneAnchor::CenterLeft:
            return {0, (windowSize[1] - paneSize[1]) / 2};
        case PaneAnchor::CenterRight:
            return {windowSize[0] - paneSize[0], (windowSize[1] - paneSize[1]) / 2};
        case PaneAnchor::Center:
            return (windowSize - paneSize) / 2;
        default:
            return {};
    }
}

Pane::Pane(GuiContext& context) : Widget(context) {
    visible = false;
}

std::expected<std::shared_ptr<Pane>, StarException> Pane::create(GuiContext& context) {
    auto pane = std::shared_ptr<Pane>(new Pane(context));
    if (auto initialized = pane->initialize_pane(); !initialized)
        return std::unexpected(std::move(initialized.error()));
    return pane;
}

std::expected<void, StarException> Pane::initialize_pane() {
    auto assets = context().content().get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/interface.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    auto field = [&](String const& key) { return json_detail::require_field(*config, key); };
    auto offset = [](auto value) { return json_decode<Vec2I>(value.get()); };
    auto color = [](auto value) { return json_decode<Color>(value.get()); };
    auto style =
        field("paneTextStyle").and_then([](auto value) { return TextStyle::create(value.get()); });
    if (!style)
        return std::unexpected(std::move(style.error()));
    auto icon = field("paneIconOffset").and_then(offset);
    if (!icon)
        return std::unexpected(std::move(icon.error()));
    auto title = field("paneTitleOffset").and_then(offset);
    if (!title)
        return std::unexpected(std::move(title.error()));
    auto subtitle = field("paneSubTitleOffset").and_then(offset);
    if (!subtitle)
        return std::unexpected(std::move(subtitle.error()));
    auto parsedTitleColor = field("paneTitleColor").and_then(color);
    if (!parsedTitleColor)
        return std::unexpected(std::move(parsedTitleColor.error()));
    auto subtitleColor = field("paneSubTitleColor").and_then(color);
    if (!subtitleColor)
        return std::unexpected(std::move(subtitleColor.error()));
    textStyle = std::move(*style);
    iconOffset = *icon;
    titleOffset = *title;
    subTitleOffset = *subtitle;
    titleColor = *parsedTitleColor;
    subTitleColor = *subtitleColor;
    return {};
}
Pane::~Pane() {
    remove_focus();
    stop_looping_sounds_();
    if (paneTitleIcon)
        paneTitleIcon->set_parent_(std::nullopt);
}

bool Pane::remove_child(Widget& member) {
    if (paneTitleIcon && std::addressof(*paneTitleIcon) == std::addressof(member)) {
        paneTitleIcon->set_parent_(std::nullopt);
        paneTitleIcon.reset();
        return true;
    }
    return Widget::remove_child(member);
}

std::expected<void, StarException> Pane::release_pointer_() {
    ++pointerRevision_;
    set_drag_active(false, {});
    auto pressed = std::move(clickDown_);
    auto hovered = std::move(mouseOver_);
    std::expected<void, StarException> result;
    if (pressed)
        result = pressed->mouse_out();
    if (hovered && hovered != pressed) {
        auto out = hovered->mouse_out();
        if (!result && !out)
            return std::unexpected(
                result.error().with_related(out.error(), "Pane mouse out failed"));
        if (!out)
            return out;
    }
    return result;
}

std::expected<void, StarException> Pane::hide() {
    ++focusRevision_;
    if (auto hidden = Widget::hide(); !hidden)
        return hidden;
    return release_pointer_();
}

std::expected<void, StarException> Pane::dismissed() {
    paneDismissed = true;
    stop_looping_sounds_();
    auto released = release_pointer_();
    auto hidden = hide();
    if (!released && !hidden)
        return std::unexpected(
            released.error().with_related(hidden.error(), "Hiding dismissed pane failed"));
    return released ? std::move(hidden) : std::move(released);
}

void Pane::dismiss() {
    paneDismissed = true;
    ++focusRevision_;
    ++pointerRevision_;
    set_drag_active(false, {});
    stop_traversals_();
}

bool Pane::is_dismissed() const {
    return paneDismissed;
}

bool Pane::is_displayed() const {
    return !paneDismissed;
}

bool Pane::accepts_input_(Widget const& widget) const {
    if (!widget.active() || !widget.interactive())
        return false;
    for (auto parent = widget.parentWidget; parent; parent = parent->get().parentWidget) {
        auto const& ancestor = parent->get();
        if (&ancestor == this)
            return visible;
        if (!ancestor.active())
            return false;
    }
    return false;
}

std::expected<bool, StarException> Pane::send_event(InputEvent const& event) {
    if (!visible)
        return false;

    auto const mouse = widgetContext.mouse_position(event);
    auto const down = std::get_if<MouseButtonDownEvent>(&event);
    if (!mouse) {
        if (down || std::holds_alternative<MouseMoveEvent>(event) ||
            std::holds_alternative<MouseButtonUpEvent>(event) ||
            std::holds_alternative<MouseWheelEvent>(event))
            return false;
        if (auto target = focusWidget_; target && accepts_input_(*target))
            return target->send_event(event);
        return false;
    }

    // Freeze hits before invoking callbacks. Most pointer events hit at most one root.
    ChildHandle first;
    List<ChildHandle> others;
    auto const revision = ++pointerRevision_;
    auto interrupted = [&] { return revision != pointerRevision_; };
    {
        ChildTraversal children(*this, true);
        while (auto child = children.next()) {
            auto& widget = child->get();
            auto const attachment = widget.attachment;
            if (!widget.in_member(*mouse) || !widget.active() || !widget.interactive() ||
                attachment != widget.attachment)
                continue;
            ChildHandle hit{children.current_child(), attachment};
            if (!first.widget)
                first = std::move(hit);
            else
                others.push_back(std::move(hit));
        }
        if (children.stopped() || interrupted())
            return false;
    }

    std::shared_ptr<Widget> target;
    if (first.current()) {
        target = first.widget->get_child_at(*mouse);
        if (interrupted())
            return false;
        if (!target)
            target = first.widget;
        if (!first.current() || !accepts_input_(*target))
            target.reset();
    }
    bool const left = down && down->mouseButton == MouseButton::Left;
    bool const takeFocus = left || (down && down->mouseButton == MouseButton::Right);
    auto const focusBeforeHover = focusRevision_;
    if (mouseOver_ != target) {
        clickDown_.reset();
        if (auto old = std::move(mouseOver_)) {
            auto const attachment = target ? target->attachment : 0;
            if (auto out = old->mouse_out(); !out)
                return std::unexpected(std::move(out.error()));
            if (interrupted())
                return false;
            if (target &&
                (target->attachment != attachment || !first.current() || !accepts_input_(*target)))
                target.reset();
        }
        if (target) {
            mouseOver_ = target;
            if (left)
                clickDown_ = target;
            if (auto over = left ? target->mouse_return_still_down() : target->mouse_over(); !over)
                return std::unexpected(std::move(over.error()));
            if (interrupted())
                return false;
        }
    } else if (left) {
        clickDown_ = target;
    } else {
        clickDown_.reset();
    }

    if (takeFocus && target && mouseOver_ == target && focusWidget_ != target &&
        focusBeforeHover == focusRevision_ && accepts_input_(*target)) {
        if (auto focused = target->focus(); !focused)
            return std::unexpected(std::move(focused.error()));
        if (interrupted())
            return false;
    }

    auto const focusAtDispatch = focusRevision_;
    bool delivered{};
    if (first.widget) {
        auto dispatch = [&](ChildHandle const& hit) -> std::expected<bool, StarException> {
            if (!hit.current() || !hit.widget->active() || !hit.widget->interactive())
                return false;
            return dispatch_child_event(*hit.widget, event);
        };
        // Keep the outer delivery marker intact if a child sends a nested event.
        bool const previous = std::exchange(focusReceived_, false);
        auto handled = dispatch(first);
        for (auto const& hit : others) {
            if (!handled || *handled || interrupted())
                break;
            handled = dispatch(hit);
        }
        delivered = std::exchange(focusReceived_, previous);
        if (!handled || *handled || interrupted())
            return handled;
    }

    if (down) {
        if (!lockPosition && in_drag_area(*mouse)) {
            set_drag_active(true, *mouse);
            return true;
        }
        if (in_window(*mouse))
            return true;
    }

    if (!delivered && focusAtDispatch == focusRevision_) {
        if (auto focus = focusWidget_; focus && accepts_input_(*focus))
            return focus->send_event(event);
    }
    return false;
}

std::expected<void, StarException> Pane::cancel_pointer_input() {
    ++pointerRevision_;
    set_drag_active(false, {});
    clickDown_.reset();
    mouseOver_.reset();
    return Widget::cancel_pointer_input();
}

void Pane::detach_input_(Widget const& subtree) {
    auto detached = [&](std::shared_ptr<Widget> const& target) {
        if (!target)
            return false;
        if (target.get() == &subtree)
            return true;
        for (auto parent = target->parentWidget; parent; parent = parent->get().parentWidget) {
            if (&parent->get() == &subtree)
                return true;
            if (&parent->get() == this)
                break;
        }
        return false;
    };
    if (detached(clickDown_)) {
        if (clickDown_ != mouseOver_)
            clickDown_->reset_pointer_state();
        clickDown_.reset();
    }
    if (detached(mouseOver_)) {
        mouseOver_->reset_pointer_state();
        mouseOver_.reset();
    }
    if (detached(focusWidget_))
        remove_focus();
}

bool Pane::has_focused_child() const {
    return static_cast<bool>(focusWidget_);
}

std::expected<void, StarException> Pane::set_focus(Widget const& focus) {
    if (focusWidget_.get() == &focus)
        return {};
    auto child = child_ptr(focus);
    if (!child)
        return std::unexpected(
            GuiException("Cannot set focus on a widget which is not a child of this pane"));
    auto const revision = ++focusRevision_;
    if (auto previous = std::move(focusWidget_)) {
        auto const attachment = child->attachment;
        if (auto blurred = previous->blur(); !blurred)
            return blurred;
        // An onBlur callback may have selected a different widget or replaced the tree.
        auto owner = child->window();
        if (revision != focusRevision_ || attachment != child->attachment || !owner ||
            &owner->get() != this)
            return {};
    }
    child->focused = true;
    focusWidget_ = std::move(child);
    return {};
}

void Pane::remove_focus(Widget const& focus) {
    if (focusWidget_.get() == &focus)
        remove_focus();
}

void Pane::remove_focus() {
    ++focusRevision_;
    if (auto previous = std::move(focusWidget_))
        previous->reset_focus_state();
}

std::optional<std::reference_wrapper<Pane const>> Pane::window() const {
    return std::cref(*this);
}

std::optional<std::reference_wrapper<Pane>> Pane::window() {
    return std::ref(*this);
}

std::expected<void, StarException> Pane::update(float dt) {
    if (!visible || members.empty())
        return {};
    ChildTraversal children(*this);
    while (auto child = children.next()) {
        auto& widget = child->get();
        if (auto updated = widget.update(dt); !updated)
            return updated;
        // A widget can arrive already focused (e.g. a detached GUI template).
        if (!children.stopped() && widget.focused && focusWidget_.get() != &widget &&
            widget.parentWidget && &widget.parentWidget->get() == this) {
            if (auto blurred = widget.blur(); !blurred)
                return blurred;
        }
    }
    if (!children.stopped() && focusWidget_) {
        auto current = focusWidget_;
        auto focused = current->has_focus();
        if (!focused)
            return std::unexpected(std::move(focused.error()));
        if (!*focused && focusWidget_ == current)
            remove_focus();
    }
    return {};
}

std::expected<void, StarException> Pane::tick(float) {
    playingSounds_.filter([](auto const& sound) { return !sound.second->finished(); });
    return {};
}

void Pane::stop_looping_sounds_() {
    playingSounds_.filter([](auto const& sound) {
        if (sound.second->loops() >= 0)
            return true;
        sound.second->stop();
        return false;
    });
}

bool Pane::drag_active() const {
    return dragging;
}

Vec2I Pane::drag_mouse_origin() const {
    return dragMouseOrigin;
}

void Pane::set_drag_active(bool dragActive, Vec2I mouseOrigin) {
    dragging = dragActive;
    dragMouseOrigin = mouseOrigin;
}

void Pane::drag(Vec2I mousePosition) {
    auto next = relative_position();
    auto const offset = drawing_offset();
    auto const extent = size();
    for (std::size_t axis = 0; axis < 2; ++axis) {
        auto const delta = std::int64_t{mousePosition[axis]} - dragMouseOrigin[axis];
        auto const local = next[axis] + delta;
        auto const screen = local + offset[axis];
        // Widget bounds are formed in local coordinates, then translated for drawing.
        if (!std::in_range<int>(delta) || !std::in_range<int>(local) ||
            !std::in_range<int>(local + extent[axis]) || !std::in_range<int>(screen) ||
            !std::in_range<int>(screen + extent[axis]))
            return;
        next[axis] = static_cast<int>(local);
    }
    set_position_if_changed(next);
    dragMouseOrigin = mousePosition;
}

bool Pane::in_window(Vec2I const& position) const {
    return screen_bound_rect().contains(position);
}

bool Pane::in_drag_area(Vec2I const& position) const {
    auto const bounds = screen_bound_rect();
    if (!bounds.contains(position))
        return false;
    auto const y = std::int64_t{position.y()} - bounds.y_min() - bgFooterSize_.y();
    return y < 0 || y > bgBodySize_.y();
}

Vec2I Pane::cursor_relative_to_pane(Vec2I const& position) const {
    auto const origin = screen_position();
    Vec2I relative;
    for (std::size_t axis = 0; axis < 2; ++axis) {
        auto const distance = std::int64_t{position[axis]} - origin[axis];
        relative[axis] =
            static_cast<int>(std::clamp<std::int64_t>(distance, std::numeric_limits<int>::min(),
                                                      std::numeric_limits<int>::max()));
    }
    return relative;
}

Vec2I Pane::center_offset() const {
    return centerOffset;
}

std::expected<void, StarException> Pane::set_bg(BGResult const& res) {
    return set_bg(res.header, res.body, res.footer);
}

std::expected<void, StarException> Pane::set_bg(String const& header, String const& body,
                                                String const& footer) {
    std::uint64_t revision{};
    if (!header.empty() || !body.empty() || !footer.empty()) {
        auto textures = widgetContext.asset_texture_group();
        if (!textures)
            return std::unexpected(std::move(textures.error()));
        revision = textures->get().revision();
    }
    // Even a repeated setBackground restores natural sizing after setSize.
    if (fitBackground_ && revision == backgroundRevision_ && header == background_.header &&
        body == background_.body && footer == background_.footer)
        return {};
    if (auto result = measure_background_(header, body, footer, revision, true); !result)
        return result;
    if (background_.header != header)
        background_.header = header;
    if (background_.body != body)
        background_.body = body;
    if (background_.footer != footer)
        background_.footer = footer;
    return {};
}

Pane::BGResult Pane::get_bg() const {
    return background_;
}

void Pane::set_size(Vec2I const& size) {
    fitBackground_ = false;
    Widget::set_size(size);
}

std::expected<void, StarException> Pane::refresh_background() {
    if (!backgroundRevision_)
        return {};
    auto textures = widgetContext.asset_texture_group();
    if (!textures)
        return std::unexpected(std::move(textures.error()));
    auto const revision = textures->get().revision();
    if (revision == backgroundRevision_)
        return {};
    return measure_background_(background_.header, background_.body, background_.footer, revision,
                               fitBackground_);
}

std::expected<bool, StarException> Pane::setup_draw_region(RectI const& region) {
    // A pane may also be rendered directly, without a manager to place it.
    if (auto result = refresh_background(); !result)
        return std::unexpected(std::move(result.error()));
    return Widget::setup_draw_region(region);
}

std::expected<void, StarException> Pane::measure_background_(String const& header,
                                                             String const& body,
                                                             String const& footer,
                                                             std::uint64_t revision, bool fit) {
    auto measure = [&](String const& path) -> std::expected<Vec2I, StarException> {
        if (path.empty())
            return Vec2I{};
        if (revision == backgroundRevision_) {
            if (path == background_.header)
                return bgHeaderSize_;
            if (path == background_.body)
                return bgBodySize_;
            if (path == background_.footer)
                return bgFooterSize_;
        }
        return widgetContext.texture_size(path).transform([](Vec2U size) { return Vec2I(size); });
    };
    auto top = measure(header);
    if (!top)
        return std::unexpected(std::move(top.error()));
    auto middle = body == header ? top : measure(body);
    if (!middle)
        return std::unexpected(std::move(middle.error()));
    auto bottom = footer == header ? top : footer == body ? middle : measure(footer);
    if (!bottom)
        return std::unexpected(std::move(bottom.error()));

    bgHeaderSize_ = *top;
    bgBodySize_ = *middle;
    bgFooterSize_ = *bottom;
    backgroundRevision_ = revision;
    fitBackground_ = fit;
    if (fit)
        Widget::set_size(
            {std::max({top->x(), middle->x(), bottom->x()}), top->y() + middle->y() + bottom->y()});
    return {};
}

void Pane::lock_position() {
    lockPosition = true;
}

void Pane::unlock_position() {
    lockPosition = false;
}

std::expected<void, StarException> Pane::set_title(std::shared_ptr<Widget> icon,
                                                   String const& title, String const& subTitle) {
    if (auto result = set_title_icon(std::move(icon)); !result)
        return result;
    paneTitle = title;
    paneSubTitle = subTitle;
    return {};
}

void Pane::set_title_string(String const& title, String const& subTitle) {
    paneTitle = title;
    paneSubTitle = subTitle;
}

std::expected<void, StarException> Pane::set_title_icon(std::shared_ptr<Widget> icon) {
    if (icon) {
        if (auto valid = check_attachment(*icon); !valid)
            return valid;
        if (auto shown = icon->show(); !shown)
            return shown;
        if (auto previous = icon->parent())
            previous->get().remove_child(*icon);
    }
    if (paneTitleIcon)
        paneTitleIcon->set_parent_(std::nullopt);
    if (icon)
        icon->set_parent_(std::ref(*this));
    paneTitleIcon = std::move(icon);
    return {};
}

String Pane::title() const {
    return paneTitle;
}

String Pane::sub_title() const {
    return paneSubTitle;
}

std::shared_ptr<Widget> Pane::title_icon() const {
    return paneTitleIcon;
}

PaneAnchor Pane::anchor() {
    return paneAnchor;
}

void Pane::set_anchor(PaneAnchor anchor) {
    paneAnchor = anchor;
}

Vec2I Pane::anchor_offset() const {
    return anchorOffset;
}

void Pane::set_anchor_offset(Vec2I offset) {
    anchorOffset = offset;
}

bool Pane::has_displayed() const {
    return hasDisplayed;
}

std::expected<std::shared_ptr<Pane>, StarException> Pane::create_tooltip(Vec2I const&) {
    return std::shared_ptr<Pane>{};
}

std::expected<std::optional<String>, StarException> Pane::cursor_override(Vec2I const&) {
    return {};
}

std::expected<std::optional<std::shared_ptr<Item>>, StarException>
Pane::shift_item_from_inventory(std::shared_ptr<Item> const&) {
    return {};
}

std::expected<LuaCallbacks, StarException> Pane::make_pane_callbacks() {
    LuaCallbacks callbacks;
    // Lua can retain these callbacks after their pane has been released.
    std::weak_ptr<Pane> owner = as<Pane>(weak_from_this().lock());
    auto registerPaneCallback = [&]<typename Function>(String name, Function function)
    requires requires { typename FunctionTraits<Function>::ArgumentTypes; }
    {
        auto guarded = [owner, function = std::move(function)]<typename... Args>(
                           std::type_identity<std::tuple<Pane&, Args...>>) mutable {
            return [owner, function = std::move(function)](
                       Args... args) mutable -> std::invoke_result_t<Function&, Pane&, Args...> {
                auto pane = owner.lock();
                if (!pane)
                    return std::unexpected(GuiException("Pane callback target no longer exists"));
                return std::invoke(function, *pane, std::forward<Args>(args)...);
            };
        }(std::type_identity<typename FunctionTraits<Function>::ArgumentTypes>{});
        return callbacks.register_callback(std::move(name), std::move(guarded));
    };

    if (auto toWidget =
            registerPaneCallback("toWidget",
                                 [](Pane& pane) -> std::expected<LuaCallbacks, StarException> {
                                     return lua_bindings::make_widget_callbacks(pane.context(),
                                                                                pane,
                                                                                pane.reader());
                                 });
        !toWidget)
        return std::unexpected(std::move(toWidget.error()));

    if (auto dismissCallback =
            registerPaneCallback("dismiss",
                                 [](Pane& pane) -> std::expected<void, StarException> {
                                     pane.dismiss();
                                     return {};
                                 });
        !dismissCallback)
        return std::unexpected(std::move(dismissCallback.error()));

    if (auto playSound =
            registerPaneCallback("playSound",
                                 [](Pane& pane, String const& audio, std::optional<int> loops,
                                    std::optional<float> volume)
                                     -> std::expected<void, StarException> {
                                     auto instance =
                                         pane.context().play_audio(audio, loops.value_or(0),
                                                                   volume.value_or(1.0f));
                                     if (!instance)
                                         return std::unexpected(std::move(instance.error()));
                                     pane.playingSounds_.emplace_back(audio, std::move(*instance));
                                     return {};
                                 });
        !playSound)
        return std::unexpected(std::move(playSound.error()));

    if (auto stopSounds =
            registerPaneCallback("stopAllSounds",
                                 [](Pane& pane, std::optional<String> const& audio)
                                     -> std::expected<bool, StarException> {
                                     bool stopped{};
                                     pane.playingSounds_.filter([&](auto const& sound) {
                                         if (audio && sound.first != *audio)
                                             return true;
                                         if (!sound.second->finished()) {
                                             sound.second->stop();
                                             stopped = true;
                                         }
                                         return false;
                                     });
                                     return stopped;
                                 });
        !stopSounds)
        return std::unexpected(std::move(stopSounds.error()));

    if (auto titleCallback =
            registerPaneCallback("setTitle",
                                 [](Pane& pane, String const& title,
                                    String const& subTitle) -> std::expected<void, StarException> {
                                     pane.set_title_string(title, subTitle);
                                     return {};
                                 });
        !titleCallback)
        return std::unexpected(std::move(titleCallback.error()));

    if (auto titleIconCallback =
            registerPaneCallback("setTitleIcon",
                                 [](Pane& pane,
                                    String const& image) -> std::expected<void, StarException> {
                                     if (auto icon = as<ImageWidget>(pane.title_icon()))
                                         return icon->set_image(image);
                                     return {};
                                 });
        !titleIconCallback)
        return std::unexpected(std::move(titleIconCallback.error()));

    if (auto getPosition =
            registerPaneCallback("getPosition",
                                 [](Pane& pane) -> std::expected<Vec2I, StarException> {
                                     return pane.relative_position();
                                 });
        !getPosition)
        return std::unexpected(std::move(getPosition.error()));
    if (auto setPositionCallback =
            registerPaneCallback("setPosition",
                                 [](Pane& pane,
                                    Vec2I const& position) -> std::expected<void, StarException> {
                                     pane.set_position(position);
                                     return {};
                                 });
        !setPositionCallback)
        return std::unexpected(std::move(setPositionCallback.error()));
    if (auto getSize = registerPaneCallback("getSize",
                                            [](Pane& pane) -> std::expected<Vec2I, StarException> {
                                                return pane.size();
                                            });
        !getSize)
        return std::unexpected(std::move(getSize.error()));
    if (auto setSizeCallback =
            registerPaneCallback("setSize",
                                 [](Pane& pane,
                                    Vec2I const& size) -> std::expected<void, StarException> {
                                     pane.set_size(size);
                                     return {};
                                 });
        !setSizeCallback)
        return std::unexpected(std::move(setSizeCallback.error()));
    if (auto setBackground = registerPaneCallback("setBackground",
                                                  [](Pane& pane, String const& header,
                                                     std::optional<String> const& body,
                                                     std::optional<String> const& footer) {
                                                      return pane.set_bg(header, body.value_or(""),
                                                                         footer.value_or(""));
                                                  });
        !setBackground)
        return std::unexpected(std::move(setBackground.error()));
    if (auto setScissoring =
            registerPaneCallback("setScissoringEnabled",
                                 [](Pane& pane,
                                    bool enabled) -> std::expected<void, StarException> {
                                     if (enabled)
                                         pane.enable_scissoring();
                                     else
                                         pane.disable_scissoring();
                                     return {};
                                 });
        !setScissoring)
        return std::unexpected(std::move(setScissoring.error()));

    if (auto addWidget =
            registerPaneCallback("addWidget",
                                 [](Pane& pane, Json const& config,
                                    std::optional<String> const& widgetName)
                                     -> std::expected<std::optional<LuaCallbacks>, StarException> {
                                     auto guiReader = pane.reader();
                                     auto widget = lua_bindings::add_widget(pane, *guiReader,
                                                                            config, widgetName);
                                     if (!widget)
                                         return std::unexpected(std::move(widget.error()));
                                     if (!*widget)
                                         return std::optional<LuaCallbacks>{};
                                     auto bindings =
                                         lua_bindings::make_widget_callbacks(pane.context(),
                                                                             **widget, guiReader);
                                     if (!bindings) {
                                         pane.remove_child(**widget);
                                         return std::unexpected(std::move(bindings.error()));
                                     }
                                     return std::optional<LuaCallbacks>(std::move(*bindings));
                                 });
        !addWidget)
        return std::unexpected(std::move(addWidget.error()));

    if (auto removeWidget =
            registerPaneCallback("removeWidget",
                                 [](Pane& pane,
                                    String const& name) -> std::expected<bool, StarException> {
                                     return pane.remove_child(name);
                                 });
        !removeWidget)
        return std::unexpected(std::move(removeWidget.error()));
    if (auto scale = registerPaneCallback("scale",
                                          [](Pane& pane) -> std::expected<float, StarException> {
                                              return pane.context().interface_scale();
                                          });
        !scale)
        return std::unexpected(std::move(scale.error()));
    if (auto displayedCallback =
            registerPaneCallback("isDisplayed",
                                 [](Pane& pane) -> std::expected<bool, StarException> {
                                     return pane.is_displayed();
                                 });
        !displayedCallback)
        return std::unexpected(std::move(displayedCallback.error()));
    if (auto focusCallback =
            registerPaneCallback("hasFocus",
                                 [](Pane& pane) {
                                     return pane.has_focus().transform([&](bool focused) {
                                         return focused || pane.has_focused_child();
                                     });
                                 });
        !focusCallback)
        return std::unexpected(std::move(focusCallback.error()));
    if (auto showCallback = registerPaneCallback("show", [](Pane& pane) { return pane.show(); });
        !showCallback)
        return std::unexpected(std::move(showCallback.error()));
    if (auto hideCallback = registerPaneCallback("hide", [](Pane& pane) { return pane.hide(); });
        !hideCallback)
        return std::unexpected(std::move(hideCallback.error()));
    if (auto anchorCallback =
            registerPaneCallback("anchor",
                                 [](Pane& pane) -> std::expected<String, StarException> {
                                     auto name = enum_name<PANE_ANCHOR_NAMES>(pane.anchor());
                                     if (!name)
                                         return std::unexpected(std::move(name.error()));
                                     return String(*name);
                                 });
        !anchorCallback)
        return std::unexpected(std::move(anchorCallback.error()));
    if (auto setAnchorCallback =
            registerPaneCallback("setAnchor",
                                 [](Pane& pane,
                                    String const& name) -> std::expected<void, StarException> {
                                     auto value = enum_value<PANE_ANCHOR_NAMES>(name);
                                     if (!value)
                                         return std::unexpected(std::move(value.error()));
                                     pane.set_anchor(*value);
                                     return {};
                                 });
        !setAnchorCallback)
        return std::unexpected(std::move(setAnchorCallback.error()));
    if (auto getOffset =
            registerPaneCallback("anchorOffset",
                                 [](Pane& pane) -> std::expected<Vec2I, StarException> {
                                     return pane.anchor_offset();
                                 });
        !getOffset)
        return std::unexpected(std::move(getOffset.error()));
    if (auto setOffset =
            registerPaneCallback("setAnchorOffset",
                                 [](Pane& pane,
                                    Vec2I offset) -> std::expected<void, StarException> {
                                     pane.set_anchor_offset(offset);
                                     return {};
                                 });
        !setOffset)
        return std::unexpected(std::move(setOffset.error()));
    if (auto getScreenPosition =
            registerPaneCallback("getScreenPosition",
                                 [](Pane& pane) -> std::expected<Vec2I, StarException> {
                                     auto window = pane.widgetContext.window_interface_size();
                                     if (!window)
                                         return std::unexpected(std::move(window.error()));
                                     Vec2I offset = pane.anchor_offset() +
                                                    pane_anchor_base(pane.anchor(), Vec2I(*window),
                                                                     pane.size());
                                     return offset + pane.relative_position();
                                 });
        !getScreenPosition)
        return std::unexpected(std::move(getScreenPosition.error()));

    if (auto setScreenPosition =
            registerPaneCallback("setScreenPosition",
                                 [](Pane& pane,
                                    Vec2I screenPos) -> std::expected<void, StarException> {
                                     auto window = pane.widgetContext.window_interface_size();
                                     if (!window)
                                         return std::unexpected(std::move(window.error()));
                                     Vec2I offset = pane.anchor_offset() +
                                                    pane_anchor_base(pane.anchor(), Vec2I(*window),
                                                                     pane.size());

                                     pane.set_position(screenPos - offset);
                                     return {};
                                 });
        !setScreenPosition)
        return std::unexpected(std::move(setScreenPosition.error()));

    return callbacks;
}

std::shared_ptr<GuiReader> Pane::reader() {
    return std::make_shared<GuiReader>(this->context());
}

std::expected<void, StarException> Pane::render_impl() {
    if (!render_active() || !backgroundRevision_)
        return {};

    auto const origin = Vec2F(screen_position());
    if (!background_.footer.empty()) {
        if (auto drawn = widgetContext.draw_interface_quad(background_.footer, origin); !drawn)
            return drawn;
    }
    if (!background_.body.empty()) {
        auto const bodyPos = origin + Vec2F(0, bgFooterSize_.y());
        if (auto drawn = widgetContext.draw_interface_quad(background_.body, bodyPos); !drawn)
            return drawn;
    }
    if (background_.header.empty())
        return {};

    auto const headerOffset = bgFooterSize_.y() + bgBodySize_.y();
    auto const headerPos = origin + Vec2F(0, headerOffset);
    if (auto drawn = widgetContext.draw_interface_quad(background_.header, headerPos); !drawn)
        return drawn;

    auto finish = [](std::expected<void, StarException> drawn,
                     std::expected<void, StarException> restored,
                     std::string_view context) -> std::expected<void, StarException> {
        if (!drawn && !restored)
            return std::unexpected(
                std::move(drawn.error()).with_related(restored.error(), std::string(context)));
        if (!drawn)
            return drawn;
        return restored;
    };
    if (auto icon = paneTitleIcon) {
        icon->set_position_if_changed(Vec2I(0, headerOffset) + iconOffset);
        if (!render_active() || icon != paneTitleIcon)
            return {};
        auto const parentClip = drawingArea;
        auto rendered = icon->render(parentClip);
        drawingArea = parentClip;
        auto result =
            finish(std::move(rendered), widgetContext.set_interface_scissor_rect(parentClip),
                   "Restoring pane scissor also failed");
        if (!result || !render_active() || icon != paneTitleIcon)
            return result;
    }

    // A header leaves the default style for subsequent children, even without text.
    if (paneTitle.empty() && paneSubTitle.empty())
        return widgetContext.clear_text_style();
    auto style = widgetContext.set_text_style(textStyle);
    if (!style)
        return std::unexpected(std::move(style.error()));
    style->get().shadow = font_mode_to_color(FontMode::Shadow).to_rgba();
    auto drawTitle = [&](String const& text, Vec2I offset,
                         Color const& color) -> std::expected<void, StarException> {
        if (text.empty())
            return {};
        style->get().color = color.to_rgba();
        auto drawn = widgetContext.render_interface_text(text, {headerPos + Vec2F(offset)});
        if (!drawn)
            return std::unexpected(std::move(drawn.error()));
        return {};
    };
    auto drawn = drawTitle(paneTitle, titleOffset, titleColor);
    if (drawn)
        drawn = drawTitle(paneSubTitle, subTitleOffset, subTitleColor);
    return finish(std::move(drawn), widgetContext.clear_text_style(),
                  "Clearing pane text style also failed");
}

}  // namespace Star
