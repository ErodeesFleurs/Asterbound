import std;
import star.format;
import star.logging;
import star.root;
import star.json;
import star.json_schema;
import star.json_codec;
import star.json_extra;
import star.math_common;
import star.vector;
import star.input_event;
import star.list;
import star.rect;
import star.string;
import star.assets;
import star.content_runtime;
import star.key_bindings;
import star.gui_context;
import star.widget;
import star.casting;
import star.scroll_area;
import star.slider_bar;
import star.pane;
import star.game_timers;
import star.pane_manager;

namespace Star {

PaneManager::PaneManager(GuiContext& context) : context_(context) {}

std::expected<std::shared_ptr<PaneManager>, StarException>
PaneManager::create(GuiContext& context) {
    auto manager = std::make_shared<PaneManager>(context);
    if (auto initialized = manager->initialize_pane_manager(); !initialized)
        return std::unexpected(std::move(initialized.error()));
    return manager;
}

std::expected<void, StarException> PaneManager::initialize_pane_manager() {
    auto assets = context_.content().get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto config = (*assets)->json("/panes.config");
    if (!config)
        return std::unexpected(std::move(config.error()));
    struct Tooltip {
        float radius;
        Vec2I offset;
        float time;
    } tooltip;
    using json_fields::read_required;
    static constexpr auto TOOLTIP =
        json_read_schema(read_required("tooltipMouseoverRadius", &Tooltip::radius),
                         read_required("tooltipMouseoverOffset", &Tooltip::offset),
                         read_required("tooltipMouseoverTime", &Tooltip::time));
    if (auto read = TOOLTIP.read_into(*config, tooltip); !read)
        return read;

    // Keep distances whose float sqrt rounds down to the radius (e.g. sqrt(2)).
    // Negative radii historically force refresh even for a stationary pointer.
    auto const radius = tooltip.radius;
    auto const cutoff =
        std::midpoint<double>(radius, std::nextafter(radius, std::numeric_limits<float>::max()));
    tooltipRadiusSquared_ = radius < 0 ? -1.0 : cutoff * cutoff;
    tooltipMouseOffset_ = tooltip.offset;
    tooltipShowTimer_ = GameTimer(tooltip.time);
    return {};
}

PaneManager::Displays& PaneManager::writable_displays_() {
    if (displays_.use_count() != 1)
        displays_ = std::make_shared<Displays>(*displays_);
    return *displays_;
}

std::expected<void, StarException> PaneManager::display_pane(PaneLayer paneLayer,
                                                             std::shared_ptr<Pane> const& pane,
                                                             DismissCallback onDismiss) {
    return display_(paneLayer, pane, std::move(onDismiss), {});
}

std::expected<void, StarException> PaneManager::display_known_absent(PaneLayer layer,
                                                                     std::shared_ptr<Pane> pane,
                                                                     DismissCallback onDismiss) {
    return display_(layer, std::move(pane), std::move(onDismiss), {}, true);
}

std::expected<void, StarException>
PaneManager::display_(PaneLayer layer, std::shared_ptr<Pane> pane, DismissCallback onDismiss,
                      std::shared_ptr<Display> tooltipParent, bool knownAbsent) {
    if (!knownAbsent && is_displayed(pane))
        return std::unexpected(GuiException("Pane displayed twice in PaneManager::displayPane"));

    bool const firstDisplay = !pane->has_displayed();
    if (firstDisplay && pane->anchor() == PaneAnchor::None) {
        auto size = window_size_();
        if (!size)
            return std::unexpected(std::move(size.error()));
        if (auto refreshed = pane->refresh_background(); !refreshed)
            return refreshed;
        auto const extent = pane->size();
        auto const offset = pane->center_offset();
        Vec2I position;
        for (std::size_t axis = 0; axis < 2; ++axis) {
            auto const center = (std::int64_t{(*size)[axis]} - extent[axis]) / 2 + offset[axis];
            if (!std::in_range<int>(center) || !std::in_range<int>(center + extent[axis]))
                return std::unexpected(
                    GuiException("Centered pane bounds exceed interface coordinates"));
            position[axis] = static_cast<int>(center);
        }
        pane->set_position(position);
    }

    auto display = std::make_shared<Display>(layer, std::move(pane), std::move(onDismiss));
    display->positionScale = new_display_scale_();
    auto& order = writable_displays_();
    order.insert(std::ranges::lower_bound(order, layer, {}, &Display::layer), display);
    if (tooltipParent) {
        activeTooltip_ = display;
        tooltipParent_ = std::move(tooltipParent);
        tooltipInitialPosition_ = tooltipLastMousePos_;
    }

    auto shown = display->pane->displayed();
    if (shown && activeTooltip_ == display) {
        if (tooltipInitialPosition_ != tooltipLastMousePos_ ||
            display_at_(tooltipLastMousePos_) != tooltipParent_)
            return dismiss_(display);
        shown = position_tooltip_(*display->pane);
    }
    if (shown && display->attached && layer == PaneLayer::ModalWindow)
        cancel_blocked_drags_();
    if (!shown && display->attached) {
        // Undo only this attempt, not a replacement installed by displayed().
        display->onDismiss = {};
        display->pane->hasDisplayed = !firstDisplay;
        if (auto removed = dismiss_(display); !removed)
            return std::unexpected(
                shown.error().with_related(removed.error(),
                                           "Rolling back the failed pane display also failed"));
    }
    return shown;
}

bool PaneManager::is_displayed(std::shared_ptr<Pane> const& pane) const {
    return std::ranges::contains(*displays_, pane, &Display::pane);
}

std::expected<void, StarException> PaneManager::dismiss_pane(std::shared_ptr<Pane> const& pane) {
    auto removed = dismiss_if_displayed(pane);
    if (!removed)
        return std::unexpected(std::move(removed.error()));
    if (!*removed)
        return std::unexpected(GuiException("No such pane in PaneManager::dismissPane"));
    return {};
}

std::expected<bool, StarException>
PaneManager::dismiss_if_displayed(std::shared_ptr<Pane> const& pane) {
    auto found = std::ranges::find(*displays_, pane, &Display::pane);
    if (found == displays_->end())
        return false;
    return dismiss_at_(found - displays_->begin()).transform([] { return true; });
}

std::expected<void, StarException> PaneManager::dismiss_(std::shared_ptr<Display> display) {
    if (!display->attached)
        return {};
    return dismiss_at_(std::ranges::find(*displays_, display) - displays_->begin());
}

std::expected<void, StarException> PaneManager::dismiss_at_(std::size_t index) {
    auto& order = writable_displays_();
    auto display = std::move(order[index]);
    order.erase(order.begin() + static_cast<std::ptrdiff_t>(index));
    display->attached = false;
    auto onDismiss = std::move(display->onDismiss);
    auto tooltip = display == tooltipParent_ ? activeTooltip_ : nullptr;
    if (display == activeTooltip_) {
        activeTooltip_.reset();
        tooltipParent_.reset();
    }

    auto result = display->pane->dismissed();
    auto combine = [&](std::expected<void, StarException> next, std::string_view context) {
        if (!next) {
            if (result)
                result = std::move(next);
            else
                result = std::unexpected(
                    std::move(result.error()).with_related(next.error(), std::string(context)));
        }
    };
    if (tooltip)
        combine(dismiss_(std::move(tooltip)), "Dismissing the tooltip also failed");
    if (onDismiss)
        combine(onDismiss(display->pane), "Pane dismissal callback also failed");
    return result;
}

std::expected<void, StarException> PaneManager::dismiss_layers_(auto matches) {
    for (auto order = displays_; auto const& display : *order) {
        if (matches(display->layer)) {
            if (auto removed = dismiss_(display); !removed)
                return removed;
        }
    }
    return {};
}

std::expected<void, StarException>
PaneManager::dismiss_all_panes(std::initializer_list<PaneLayer> paneLayers) {
    return dismiss_layers_(
        [&](PaneLayer layer) { return std::ranges::contains(paneLayers, layer); });
}

std::expected<void, StarException> PaneManager::dismiss_all_panes() {
    return dismiss_layers_([](PaneLayer) { return true; });
}

bool PaneManager::has_pane(std::initializer_list<PaneLayer> layers) const {
    return std::ranges::any_of(*displays_, [&](auto const& display) {
        return std::ranges::contains(layers, display->layer);
    });
}

std::shared_ptr<Pane> PaneManager::top_pane(std::initializer_list<PaneLayer> paneLayers) const {
    for (auto const& display : *displays_) {
        if (std::ranges::contains(paneLayers, display->layer))
            return display->pane;
    }
    return {};
}

std::shared_ptr<Pane> PaneManager::top_pane() const {
    return displays_->empty() ? nullptr : displays_->front()->pane;
}

std::expected<void, StarException> PaneManager::bring_to_top(std::shared_ptr<Pane> const& pane) {
    auto found = std::ranges::find(*displays_, pane, &Display::pane);
    if (found == displays_->end())
        return std::unexpected(GuiException("Pane was not displayed in PaneManager::bringToTop"));
    auto first = std::ranges::lower_bound(*displays_, (*found)->layer, {}, &Display::layer);
    if (first != found) {
        auto const from = found - displays_->begin();
        auto const to = first - displays_->begin();
        auto begin = writable_displays_().begin();
        std::rotate(begin + to, begin + from, begin + from + 1);
    }
    return {};
}

namespace {

std::expected<Vec2I, StarException> pane_offset(Pane& pane, Vec2I bounds, Vec2I size) {
    if (size[0] < 0 || size[1] < 0)
        return std::unexpected(GuiException("Negative pane size"));
    auto const anchor = pane.anchor();
    auto offset = pane.anchor_offset();
    if (anchor != PaneAnchor::None && anchor != PaneAnchor::BottomLeft) {
        auto const base = pane_anchor_base(anchor, bounds, size);
        for (std::size_t axis = 0; axis < 2; ++axis) {
            auto const value = std::int64_t{offset[axis]} + base[axis];
            if (!std::in_range<int>(value))
                return std::unexpected(GuiException("Pane anchor offset out of range"));
            offset[axis] = static_cast<int>(value);
        }
    }
    return offset;
}

// Widget constructs the local rectangle first, then translates it to the screen.
bool valid_pane_bounds(Vec2I position, Vec2I offset, Vec2I size) {
    for (std::size_t axis = 0; axis < 2; ++axis) {
        auto const local = std::int64_t{position[axis]};
        auto const screen = local + offset[axis];
        if (!std::in_range<int>(local + size[axis]) || !std::in_range<int>(screen) ||
            !std::in_range<int>(screen + size[axis]))
            return false;
    }
    return true;
}

}  // namespace

std::expected<void, StarException>
PaneManager::bring_pane_adjacent(std::shared_ptr<Pane> const& anchor,
                                 std::shared_ptr<Pane> const& adjacent, float gap) {
    if (!is_finite(gap) || double(gap) < std::numeric_limits<int>::min() ||
        static_cast<double>(gap) > std::numeric_limits<int>::max())
        return std::unexpected(GuiException("Adjacent pane gap out of range"));
    auto bounds = window_size_();
    if (!bounds)
        return std::unexpected(std::move(bounds.error()));
    if (auto scaled = sync_scale_(); !scaled)
        return scaled;
    if (auto refreshed = anchor->refresh_background(); !refreshed)
        return refreshed;
    if (auto refreshed = adjacent->refresh_background(); !refreshed)
        return refreshed;

    auto const origin = anchor->relative_position();
    auto const anchorSize = anchor->size();
    auto const size = adjacent->size();
    auto anchorOffset = pane_offset(*anchor, *bounds, anchorSize);
    if (!anchorOffset)
        return std::unexpected(std::move(anchorOffset.error()));
    auto offset = pane_offset(*adjacent, *bounds, size);
    if (!offset)
        return std::unexpected(std::move(offset.error()));

    // Prefer right, left, above, below. Center the other axis, pinning oversized
    // windows to the origin rather than clamping against a negative maximum.
    Vec2I position;
    bool placed{};
    for (std::size_t axis = 0; axis < 2; ++axis) {
        auto const start = std::int64_t{origin[axis]} + (*anchorOffset)[axis];
        auto const limit = (*bounds)[axis] - size[axis];
        auto screen = std::clamp<std::int64_t>(start + anchorSize[axis] / 2 - size[axis] / 2, 0,
                                               std::max(limit, 0));
        if (!placed) {
            auto const after = start + anchorSize[axis] + static_cast<int>(gap);
            auto const before = start - static_cast<int>(gap) - size[axis];
            if (after >= 0 && after <= limit) {
                screen = after;
                placed = true;
            } else if (before >= 0 && before <= limit) {
                screen = before;
                placed = true;
            }
        }
        auto const local = screen - (*offset)[axis];
        if (!std::in_range<int>(local) || !std::in_range<int>(local + size[axis]))
            return std::unexpected(GuiException("Adjacent pane position out of range"));
        position[axis] = static_cast<int>(local);
    }

    if (auto raised = bring_to_top(adjacent); !raised)
        return raised;
    adjacent->set_position(position);
    adjacent->set_drawing_offset(*offset);
    return {};
}

PaneManager::InputRange PaneManager::input_range_(InputRange order) {
    // The order is pinned by the caller. A modal blocks even a miss or a
    // layer-filtered lookup, but hidden and noninteractive modals do not.
    for (std::size_t i = 0; i < order.size(); ++i) {
        auto const& display = order[i];
        if (display->layer > PaneLayer::ModalWindow)
            break;
        if (display->layer == PaneLayer::ModalWindow && display->accepts_input())
            return order.first(i + 1);
    }
    return order;
}

std::shared_ptr<Pane> PaneManager::get_pane_at(std::initializer_list<PaneLayer> paneLayers,
                                               Vec2I const& position) const {
    if (!paneLayers.size())
        return {};
    auto display = display_at_(position, paneLayers);
    return display ? display->pane : nullptr;
}

std::shared_ptr<PaneManager::Display>
PaneManager::display_at_(Vec2I const& position, std::initializer_list<PaneLayer> layers) const {
    for (auto order = displays_; auto const& display : input_range_(*order)) {
        if (display != activeTooltip_ &&
            (!layers.size() || std::ranges::contains(layers, display->layer)) &&
            display->accepts_input() && display->pane->in_window(position))
            return display;
    }
    return {};
}

std::shared_ptr<Pane> PaneManager::get_pane_at(Vec2I const& position) const {
    auto display = display_at_(position, {});
    return display ? display->pane : nullptr;
}

List<std::shared_ptr<Pane>> PaneManager::get_all_panes() const {
    List<std::shared_ptr<Pane>> list;
    list.reserve(displays_->size());
    for (auto const& display : *displays_) {
        if (display != activeTooltip_)
            list.push_back(display->pane);
    }
    return list;
}

void PaneManager::set_background_widget(std::shared_ptr<Widget> bg) {
    backgroundWidget_ = std::move(bg);
}

std::expected<void, StarException> PaneManager::dismiss_where(
    std::function<std::expected<bool, StarException>(std::shared_ptr<Pane> const&)> func) {
    if (!func)
        return {};

    for (auto order = displays_; auto const& display : *order) {
        if (!display->attached)
            continue;
        auto matches = func(display->pane);
        if (!matches)
            return std::unexpected(std::move(matches.error()));
        if (*matches) {
            if (auto removed = dismiss_(display); !removed)
                return removed;
        }
    }
    return {};
}

std::expected<PaneManager::KeyboardCapture, StarException> PaneManager::keyboard_capture() const {
    auto order = displays_;
    return keyboard_capture_(input_range_(*order));
}

std::expected<PaneManager::KeyboardCapture, StarException>
PaneManager::keyboard_capture_(InputRange input) const {
    for (auto const& display : input) {
        if (display == activeTooltip_ || !display->accepts_input())
            continue;
        auto capturer = display->pane->keyboard_capturer();
        if (!capturer)
            return std::unexpected(std::move(capturer.error()));
        if (capturer->widget && display->attached)
            return KeyboardCapture{display->pane, std::move(capturer->widget), capturer->mode};
    }
    return {};
}

std::expected<std::shared_ptr<Pane>, StarException> PaneManager::keyboard_captured_pane() const {
    return keyboard_capture().transform([](auto&& capture) { return std::move(capture.pane); });
}

std::expected<std::shared_ptr<Widget>, StarException>
PaneManager::keyboard_captured_widget() const {
    return keyboard_capture().transform([](auto&& capture) { return std::move(capture.widget); });
}

std::expected<bool, StarException> PaneManager::keyboard_captured_for_text_input() const {
    return keyboard_capture().transform(
        [](auto const& capture) { return capture.mode == KeyboardCaptureMode::TextInput; });
}

std::expected<List<std::shared_ptr<Pane>>, StarException> PaneManager::input_target_panes() const {
    auto order = displays_;
    auto input = input_range_(*order);
    auto captured = keyboard_capture_(input);
    if (!captured)
        return std::unexpected(std::move(captured.error()));
    List<std::shared_ptr<Pane>> targets;
    if (captured->pane) {
        targets.push_back(std::move(captured->pane));
        return targets;
    }
    for (auto const& display : input) {
        if (display != activeTooltip_ && display->accepts_input())
            targets.push_back(display->pane);
    }
    return targets;
}

void PaneManager::cancel_drags_(InputRange blocked) {
    for (auto const& display : blocked) {
        if (!display->attached)
            continue;
        auto& pane = *display->pane;
        if (pane.drag_active())
            pane.set_drag_active(false, {});
        // A thumb owns focus during capture. Don't cancel unrelated editors or queued canvas input.
        if (auto area = as<ScrollArea>(pane.focusWidget_); area && area->drag_)
            area->end_drag_();
        else if (auto slider = as<SliderBarWidget>(pane.focusWidget_); slider && slider->drag_)
            slider->cancel_drag_();
    }
}

void PaneManager::cancel_blocked_drags_() {
    auto order = displays_;
    cancel_drags_(InputRange{*order}.subspan(input_range_(*order).size()));
}

std::expected<bool, StarException> PaneManager::send_input_event(InputEvent const& event) {
    auto order = displays_;
    auto input = input_range_(*order);
    auto dispatch = [&](std::shared_ptr<Pane> const& pane) -> std::expected<bool, StarException> {
        auto handled = pane->send_event(event);
        if (handled || !handled.error().is<PaneInputException>() ||
            handled.error().has_related_error())
            return handled;

        // Consume the event even if the callback replaced its own display. Never reset
        // a replacement's focus or pass the failed click through to the window below.
        auto const& display = *std::ranges::find(input, pane, &Display::pane);
        if (display->attached) {
            pane->remove_focus();
            auto reset = pane->cancel_pointer_input();
            if (!reset)
                return std::unexpected(
                    handled.error().with_related(reset.error(),
                                                 "Cancelling failed pane input also failed"));
            if (auto removed = dismiss_(display); !removed)
                return std::unexpected(
                    handled.error().with_related(removed.error(),
                                                 "Dismissing failed input pane also failed"));
        }
        if (auto logged =
                context_.root().logger().warn_exception(Star::format("Rejected input in {}",
                                                                     pane->dynamic_type_name()),
                                                        handled.error());
            !logged)
            return std::unexpected(std::move(logged.error()));
        return true;
    };
    bool const moving = std::holds_alternative<MouseMoveEvent>(event);
    bool const pressing = std::holds_alternative<MouseButtonDownEvent>(event);
    bool const releasing = std::holds_alternative<MouseButtonUpEvent>(event);
    if (moving || pressing || releasing || std::holds_alternative<MouseWheelEvent>(event)) {
        auto position = context_.mouse_position(event);
        if (!position)
            return false;
        if (std::holds_alternative<MouseWheelEvent>(event)) {
            // Global wheel shortcuts run last, within the same modal/input snapshot.
            for (bool fallback : {false, true}) {
                for (auto const& display : input) {
                    if (display->pane->wheelFallback != fallback || display == activeTooltip_ ||
                        !display->accepts_input())
                        continue;
                    auto handled = dispatch(display->pane);
                    if (!handled || *handled)
                        return handled;
                }
            }
            return false;
        }
        if (moving)
            tooltipLastMousePos_ = *position;
        if (moving || releasing) {
            // An already attached modal may have become visible since the press.
            cancel_drags_(InputRange{*order}.subspan(input.size()));
            for (auto const& display : input) {
                if (!display->pane->drag_active() || display == activeTooltip_ ||
                    !display->accepts_input())
                    continue;
                if (moving)
                    display->pane->drag(*position);
                else
                    display->pane->set_drag_active(false, {});
                return true;
            }
        } else if (pressing) {
            tooltipShowTimer_.reset();
            if (activeTooltip_) {
                if (auto removed = dismiss_(activeTooltip_); !removed)
                    return std::unexpected(std::move(removed.error()));
            }
        }
    } else if (std::holds_alternative<KeyDownEvent>(event) ||
               std::holds_alternative<KeyUpEvent>(event) ||
               std::holds_alternative<TextInputEvent>(event)) {
        // Only the first closeable window can intercept GuiClose, and only
        // through a key-event capturer. A text editor does not block closing.
        if (context_.has_action(event, InterfaceAction::GuiClose)) {
            for (auto const& display : input) {
                if ((display->layer != PaneLayer::ModalWindow &&
                     display->layer != PaneLayer::Window) ||
                    !display->accepts_input())
                    continue;
                auto capturer = display->pane->keyboard_capturer();
                if (!capturer)
                    return std::unexpected(std::move(capturer.error()));
                if (capturer->mode == KeyboardCaptureMode::KeyEvents && display->attached) {
                    auto handled = dispatch(display->pane);
                    if (!handled || *handled)
                        return handled;
                }
                if (auto removed = dismiss_(display); !removed)
                    return std::unexpected(std::move(removed.error()));
                return true;
            }
        }

        auto captured = keyboard_capture_(input);
        if (!captured)
            return std::unexpected(std::move(captured.error()));
        if (captured->pane)
            return dispatch(captured->pane);
    }

    for (auto const& display : input) {
        if (display == activeTooltip_ || !display->accepts_input())
            continue;
        auto consumed = dispatch(display->pane);
        if (!consumed)
            return consumed;
        if (*consumed) {
            if (pressing && display->attached &&
                (display->layer == PaneLayer::Window || display->layer == PaneLayer::ModalWindow)) {
                if (auto raised = bring_to_top(display->pane); !raised)
                    return std::unexpected(std::move(raised.error()));
            }
            return true;
        }
    }
    return false;
}

std::expected<void, StarException> PaneManager::cancel_pointer_input() {
    for (auto order = displays_; auto const& display : *order) {
        if (display->attached && display != activeTooltip_ && display->pane->active()) {
            if (auto reset = display->pane->cancel_pointer_input(); !reset)
                return reset;
        }
    }
    return {};
}

float PaneManager::new_display_scale_() {
    auto const scale = context_.interface_scale();
    // The scale may change back before the next render.
    if (commonScale_ != scale)
        commonScale_ = 0;
    return scale;
}

std::expected<void, StarException> PaneManager::sync_scale_() {
    auto const scale = context_.interface_scale();
    if (commonScale_ == scale)
        return {};

    // Migrate all layers together, including hidden panes. Commit the scale per
    // display so retrying a failed pass never scales an already migrated prefix.
    commonScale_ = 0;
    auto order = displays_;
    for (auto const& display : *order) {
        if (!display->attached || display->positionScale == scale || display == activeTooltip_)
            continue;
        auto& pane = *display->pane;
        auto position = pane.relative_position();
        auto const ratio = static_cast<double>(scale) / display->positionScale;
        for (std::size_t axis = 0; axis < 2; ++axis) {
            auto const value = std::round(position[axis] * ratio);
            if (!is_finite(value) || value < std::numeric_limits<int>::min() ||
                value > std::numeric_limits<int>::max())
                return std::unexpected(GuiException("Scaled pane position out of range"));
            position[axis] = static_cast<int>(value);
        }
        if (!valid_pane_bounds(position, pane.drawing_offset(), pane.size()))
            return std::unexpected(GuiException("Scaled pane bounds out of range"));
        display->positionScale = scale;
        pane.set_position_if_changed(position);
    }
    if (order == displays_)
        commonScale_ = scale;
    return {};
}

std::expected<void, StarException> PaneManager::render() {
    return render_layers_(PaneLayer::Tooltip, PaneLayer::Background, true);
}

std::expected<void, StarException> PaneManager::render_layers(PaneLayer front, PaneLayer back) {
    return render_layers_(front, back, false);
}

std::expected<void, StarException> PaneManager::render_layers_(PaneLayer front, PaneLayer back,
                                                               bool withBackground) {
    auto rendered = render_contents_(front, back, withBackground);
    auto restored = context_.reset_interface_scissor_rect();
    if (!rendered && !restored)
        return std::unexpected(
            std::move(rendered.error())
                .with_related(restored.error(),
                              "Resetting the interface scissor rectangle also failed"));
    return rendered ? std::move(restored) : std::move(rendered);
}

std::expected<void, StarException> PaneManager::render_contents_(PaneLayer front, PaneLayer back,
                                                                 bool withBackground) {
    auto bounds = window_size_();
    if (!bounds)
        return std::unexpected(std::move(bounds.error()));
    RectI const region{Vec2I(), *bounds};
    auto order = displays_;
    if (withBackground && backgroundWidget_) {
        auto background = backgroundWidget_;
        background->set_position((*bounds - background->size()) / 2);
        if (auto rendered = background->render(region); !rendered)
            return rendered;
    }

    if (auto scaled = sync_scale_(); !scaled)
        return scaled;
    auto first = order->begin();
    auto last = order->end();
    if (front != PaneLayer::Tooltip)
        first = std::ranges::lower_bound(first, last, front, {}, &Display::layer);
    if (back != PaneLayer::Background)
        last = std::ranges::upper_bound(first, last, back, {}, &Display::layer);
    while (last != first) {
        auto const& display = *--last;
        if (!display->attached || !display->pane->active())
            continue;
        auto& pane = *display->pane;
        // Only an automatically sized, anchored pane needs its background
        // measured before placement. Pane::setup_draw_region handles the rest.
        if (pane.fitBackground_ && pane.anchor() != PaneAnchor::None &&
            pane.anchor() != PaneAnchor::BottomLeft) {
            if (auto refreshed = pane.refresh_background(); !refreshed)
                return refreshed;
        }
        auto const size = pane.size();
        auto offset = pane_offset(pane, *bounds, size);
        if (!offset)
            return std::unexpected(std::move(offset.error()));
        if (!valid_pane_bounds(pane.relative_position(), *offset, size))
            return std::unexpected(GuiException("Pane bounds out of range"));
        pane.set_drawing_offset(*offset);
        if (display->attached) {
            if (auto rendered = pane.render(region); !rendered)
                return rendered;
        }
    }
    return {};
}

std::expected<void, StarException> PaneManager::update_tooltip_(float dt) {
    bool const expired = tooltipShowTimer_.tick(dt);
    if (!expired && !activeTooltip_)
        return {};

    auto const mouse = tooltipLastMousePos_;
    auto parent = display_at_(mouse, {});
    if (!expired && parent == tooltipParent_ &&
        vmag_squared(Vec2F(tooltipInitialPosition_) - Vec2F(mouse)) <= tooltipRadiusSquared_)
        return position_tooltip_(*activeTooltip_->pane);

    // Even a stationary pointer can hover dynamic content. Both dismissal and
    // creation callbacks may replace the display or open a modal over it.
    tooltipShowTimer_.reset();
    auto stillTargeted = [&] {
        return !activeTooltip_ && mouse == tooltipLastMousePos_ && display_at_(mouse, {}) == parent;
    };
    if (activeTooltip_) {
        if (auto removed = dismiss_(activeTooltip_); !removed)
            return removed;
        if (!parent || !stillTargeted())
            return {};
    } else if (!parent) {
        return {};
    }

    auto tooltip = parent->pane->create_tooltip(mouse);
    if (!tooltip)
        return std::unexpected(std::move(tooltip.error()));
    if (!*tooltip || !stillTargeted())
        return {};
    return display_(PaneLayer::Tooltip, std::move(*tooltip), {}, std::move(parent), false);
}

std::expected<void, StarException> PaneManager::position_tooltip_(Pane& tooltip) {
    auto window = context_.window_size();
    if (!window)
        return std::unexpected(std::move(window.error()));
    if (auto refreshed = tooltip.refresh_background(); !refreshed)
        return refreshed;
    // The last partial interface pixel cannot contain a full tooltip pixel.
    auto const bounds = Vec2F(*window) / context_.interface_scale();
    auto const size = tooltip.size();
    Vec2I position;
    for (std::size_t axis = 0; axis < 2; ++axis) {
        auto const mouse = std::int64_t{tooltipLastMousePos_[axis]};
        auto const offset = tooltipMouseOffset_[axis];
        auto const limit =
            static_cast<std::int64_t>(std::clamp<double>(double{bounds[axis]} - size[axis], 0,
                                                         std::numeric_limits<int>::max()));
        auto origin = mouse + offset - (axis == 1 ? size[axis] : 0);
        if (origin < 0 || origin > limit)
            origin = mouse - offset - (axis == 0 ? size[axis] : 0);
        // Pin oversized axes at zero when neither direction fits.
        position[axis] = static_cast<int>(std::clamp<std::int64_t>(origin, 0, limit));
    }
    tooltip.set_position_if_changed(position);
    return {};
}

std::expected<void, StarException> PaneManager::update(float dt) {
    auto order = displays_;
    if (auto tooltip = update_tooltip_(dt); !tooltip)
        return tooltip;
    for (auto const& display : *order) {
        if (display->attached && display->pane->is_dismissed()) {
            if (auto removed = dismiss_(display); !removed)
                return removed;
        }
    }

    for (auto const& display : std::views::reverse(*order)) {
        if (!display->attached)
            continue;
        if (auto ticked = display->pane->tick(dt); !ticked)
            return ticked;
        if (display->attached && display->pane->active()) {
            if (auto updated = display->pane->update(dt); !updated)
                return updated;
        }
    }
    return {};
}

std::expected<Vec2I, StarException> PaneManager::window_size_() const {
    auto size = context_.window_interface_size();
    if (!size)
        return std::unexpected(std::move(size.error()));
    return Vec2I(*size);
}

}  // namespace Star
