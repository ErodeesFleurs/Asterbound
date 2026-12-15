import std;
import star.format;
import star.json;
import star.json_extra;
import star.vector;
import star.input_event;
import star.list;
import star.rect;
import star.bi_map;
import star.string;
import star.set;
import star.assets;
import star.root;
import star.key_bindings;
import star.gui_context;
import star.widget;
import star.pane;
import star.game_timers;
import star.pane_manager;

namespace Star {

extern std::expected<EnumMap<PaneLayer>, StarException> const PANE_LAYER_NAMES =
    EnumMap<PaneLayer>::create({{PaneLayer::Tooltip, "Tooltip"},
                                {PaneLayer::ModalWindow, "ModalWindow"},
                                {PaneLayer::Window, "Window"},
                                {PaneLayer::Hud, "Hud"},
                                {PaneLayer::World, "World"},
                                {PaneLayer::Background, "Background"}});

PaneManager::PaneManager(GuiContext& context) : context_(context) {}

std::expected<std::shared_ptr<PaneManager>, StarException>
PaneManager::create(GuiContext& context) {
    auto manager = std::make_shared<PaneManager>(context);
    auto initialized = manager->initialize_pane_manager();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return manager;
}

std::expected<void, StarException> PaneManager::initialize_pane_manager() {
    auto assets = context_.root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto radiusJson = (*assets)->json("/panes.config:tooltipMouseoverRadius");
    if (!radiusJson)
        return std::unexpected(std::move(radiusJson.error()));
    auto radius = radiusJson->to_float();
    if (!radius)
        return std::unexpected(std::move(radius.error()));
    auto offsetJson = (*assets)->json("/panes.config:tooltipMouseoverOffset");
    if (!offsetJson)
        return std::unexpected(std::move(offsetJson.error()));
    auto offset = json_to_vec2i(*offsetJson);
    if (!offset)
        return std::unexpected(std::move(offset.error()));
    auto timeJson = (*assets)->json("/panes.config:tooltipMouseoverTime");
    if (!timeJson)
        return std::unexpected(std::move(timeJson.error()));
    auto time = timeJson->to_float();
    if (!time)
        return std::unexpected(std::move(time.error()));
    tooltipMouseoverRadius_ = *radius;
    tooltipMouseOffset_ = *offset;
    tooltipShowTimer_ = GameTimer(*time);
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

std::expected<void, StarException>
PaneManager::display_(PaneLayer layer, std::shared_ptr<Pane> pane, DismissCallback onDismiss,
                      std::shared_ptr<Display> tooltipParent) {
    if (is_displayed(pane))
        return std::unexpected(GuiException("Pane displayed twice in PaneManager::displayPane"));

    bool const firstDisplay = !pane->has_displayed();
    if (firstDisplay && pane->anchor() == PaneAnchor::None) {
        auto size = window_size_();
        if (!size)
            return std::unexpected(std::move(size.error()));
        if (auto refreshed = pane->refresh_background(); !refreshed)
            return refreshed;
        pane->set_position((*size - pane->size()) / 2 + pane->center_offset());
    }

    auto display = std::make_shared<Display>(layer, std::move(pane), std::move(onDismiss));
    auto& order = writable_displays_();
    order.insert(std::ranges::lower_bound(order, layer, {}, &Display::layer), display);
    if (tooltipParent) {
        activeTooltip_ = display;
        tooltipParent_ = std::move(tooltipParent);
        tooltipInitialPosition_ = tooltipLastMousePos_;
    }

    auto shown = display->pane->displayed();
    if (shown && activeTooltip_ == display)
        shown = position_tooltip_(*display->pane);
    if (!shown && display->attached) {
        // Undo only this attempt, not a replacement installed by displayed().
        display->onDismiss = {};
        display->pane->hasDisplayed = !firstDisplay;
        if (auto removed = dismiss_(display); !removed)
            return std::unexpected(shown.error().with_related(
                removed.error(), "Rolling back the failed pane display also failed"));
    }
    return shown;
}

bool PaneManager::is_displayed(std::shared_ptr<Pane> const& pane) const {
    return std::ranges::find(*displays_, pane, &Display::pane) != displays_->end();
}

std::expected<void, StarException> PaneManager::dismiss_pane(std::shared_ptr<Pane> const& pane) {
    auto found = std::ranges::find(*displays_, pane, &Display::pane);
    if (found == displays_->end())
        return std::unexpected(GuiException("No such pane in PaneManager::dismissPane"));
    return dismiss_(*found);
}

std::expected<void, StarException> PaneManager::dismiss_(std::shared_ptr<Display> display) {
    if (!display->attached)
        return {};
    display->attached = false;
    std::erase(writable_displays_(), display);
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

std::expected<void, StarException>
PaneManager::dismiss_all_panes(Set<PaneLayer> const& paneLayers) {
    for (auto order = displays_; auto const& display : *order) {
        if (paneLayers.contains(display->layer)) {
            if (auto removed = dismiss_(display); !removed)
                return removed;
        }
    }
    return {};
}

std::expected<void, StarException> PaneManager::dismiss_all_panes() {
    for (auto order = displays_; auto const& display : *order) {
        if (auto removed = dismiss_(display); !removed)
            return removed;
    }
    return {};
}

std::shared_ptr<Pane> PaneManager::top_pane(Set<PaneLayer> const& paneLayers) const {
    for (auto const& display : *displays_) {
        if (paneLayers.contains(display->layer))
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

std::expected<void, StarException>
PaneManager::bring_pane_adjacent(std::shared_ptr<Pane> const& anchor,
                                 std::shared_ptr<Pane> const& adjacent, int gap) {
    auto size = window_size_();
    if (!size)
        return std::unexpected(std::move(size.error()));
    Vec2I centerAdjacent = anchor->position() + (anchor->size() / 2) - (adjacent->size() / 2);
    centerAdjacent =
        centerAdjacent.piecewise_clamp(Vec2I(),
                                       *size - adjacent->size());  // keeps pane inside window

    if (anchor->position()[0] + anchor->size()[0] + gap + adjacent->size()[0] <= (*size)[0])
        adjacent->set_position(Vec2I(anchor->position()[0] + anchor->size()[0] + gap,
                                     centerAdjacent[1]));  // place to the right
    else if (anchor->position()[0] - gap - adjacent->size()[0] >= 0)
        adjacent->set_position(Vec2I(anchor->position()[0] - gap - adjacent->size()[0],
                                     centerAdjacent[1]));  // place to the left
    else if (anchor->position()[1] + anchor->size()[1] + gap + adjacent->size()[1] <= (*size)[1])
        adjacent->set_position(Vec2I(centerAdjacent[0], anchor->position()[1] + anchor->size()[1] +
                                                            gap));  // place above
    else if (anchor->position()[1] - gap - adjacent->size()[1] >= 0)
        adjacent->set_position(Vec2I(centerAdjacent[0], anchor->position()[1] - gap -
                                                            adjacent->size()[1]));  // place below
    else
        adjacent->set_position(centerAdjacent);

    return bring_to_top(adjacent);
}

std::shared_ptr<Pane> PaneManager::get_pane_at(Set<PaneLayer> const& paneLayers,
                                               Vec2I const& position) const {
    for (auto order = displays_; auto const& display : *order) {
        if (paneLayers.contains(display->layer) && display->accepts_input() &&
            display->pane->in_window(position))
            return display->pane;
    }
    return {};
}

std::shared_ptr<PaneManager::Display> PaneManager::display_at_(Vec2I const& position) const {
    for (auto order = displays_; auto const& display : *order) {
        if (display != activeTooltip_ && display->accepts_input() &&
            display->pane->in_window(position))
            return display;
    }
    return {};
}

std::shared_ptr<Pane> PaneManager::get_pane_at(Vec2I const& position) const {
    auto display = display_at_(position);
    return display ? display->pane : nullptr;
}

List<std::shared_ptr<Pane>> PaneManager::get_all_panes() {
    List<std::shared_ptr<Pane>> list;
    list.reserve(displays_->size());
    for (auto order = displays_; auto const& display : *order) {
        if (display->attached && display != activeTooltip_ && display->pane->active())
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

std::expected<std::pair<std::shared_ptr<Pane>, std::shared_ptr<Widget>>, StarException>
PaneManager::keyboard_capture() const {
    for (auto order = displays_; auto const& display : *order) {
        if (!display->accepts_input())
            continue;
        auto capturer = display->pane->keyboard_capturer();
        if (!capturer)
            return std::unexpected(std::move(capturer.error()));
        if (*capturer && display->attached)
            return std::pair{display->pane, std::move(*capturer)};
    }
    return {};
}

std::expected<std::shared_ptr<Pane>, StarException> PaneManager::keyboard_captured_pane() const {
    return keyboard_capture().transform([](auto capture) { return std::move(capture.first); });
}

std::expected<std::shared_ptr<Widget>, StarException>
PaneManager::keyboard_captured_widget() const {
    return keyboard_capture().transform([](auto capture) { return std::move(capture.second); });
}

std::expected<bool, StarException> PaneManager::keyboard_captured_for_text_input() const {
    auto widget = keyboard_captured_widget();
    if (!widget)
        return std::unexpected(std::move(widget.error()));
    if (!*widget)
        return false;
    auto mode = (*widget)->keyboard_capture_mode();
    if (!mode)
        return std::unexpected(std::move(mode.error()));
    return *mode == KeyboardCaptureMode::TextInput;
}

std::expected<List<std::shared_ptr<Pane>>, StarException> PaneManager::input_target_panes() const {
    auto order = displays_;
    auto captured = keyboard_captured_pane();
    if (!captured)
        return std::unexpected(std::move(captured.error()));
    List<std::shared_ptr<Pane>> targets;
    if (*captured) {
        targets.push_back(std::move(*captured));
        return targets;
    }
    for (auto const& display : *order) {
        if (!display->accepts_input())
            continue;
        targets.push_back(display->pane);
        if (display->layer == PaneLayer::ModalWindow)
            break;
    }
    return targets;
}

std::expected<bool, StarException> PaneManager::send_input_event(InputEvent const& event) {
    bool const moving = std::holds_alternative<MouseMoveEvent>(event);
    bool const pressing = std::holds_alternative<MouseButtonDownEvent>(event);
    bool const releasing = std::holds_alternative<MouseButtonUpEvent>(event);
    auto order = displays_;
    if (moving || pressing || releasing || std::holds_alternative<MouseWheelEvent>(event)) {
        auto position = context_.mouse_position(event);
        if (!position)
            return false;
        if (moving)
            tooltipLastMousePos_ = *position;
        if (moving || releasing) {
            for (auto const& display : *order) {
                if (!display->pane->drag_active() || !display->accepts_input())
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
            for (auto const& display : *order) {
                if ((display->layer != PaneLayer::ModalWindow &&
                     display->layer != PaneLayer::Window) || !display->accepts_input())
                    continue;
                auto capturer = display->pane->keyboard_capturer();
                if (!capturer)
                    return std::unexpected(std::move(capturer.error()));
                if (*capturer && display->attached) {
                    auto mode = (*capturer)->keyboard_capture_mode();
                    if (!mode)
                        return std::unexpected(std::move(mode.error()));
                    if (*mode == KeyboardCaptureMode::KeyEvents && display->attached) {
                        auto handled = display->pane->send_event(event);
                        if (!handled || *handled)
                            return handled;
                    }
                }
                if (auto removed = dismiss_(display); !removed)
                    return std::unexpected(std::move(removed.error()));
                return true;
            }
        }

        auto captured = keyboard_captured_pane();
        if (!captured)
            return std::unexpected(std::move(captured.error()));
        if (*captured)
            return (*captured)->send_event(event);
    }

    for (auto const& display : *order) {
        if (!display->accepts_input())
            continue;
        auto consumed = display->pane->send_event(event);
        if (!consumed)
            return std::unexpected(std::move(consumed.error()));
        if (*consumed) {
            if (pressing && display->attached &&
                (display->layer == PaneLayer::Window || display->layer == PaneLayer::ModalWindow)) {
                if (auto raised = bring_to_top(display->pane); !raised)
                    return std::unexpected(std::move(raised.error()));
            }
            return true;
        }
        if (display->layer == PaneLayer::ModalWindow)
            break;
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

std::expected<void, StarException> PaneManager::render() {
    return render_layers_(PaneLayer::Tooltip, PaneLayer::Background, true);
}

std::expected<void, StarException> PaneManager::render_layers(PaneLayer front, PaneLayer back) {
    return render_layers_(front, back, false);
}

std::expected<void, StarException>
PaneManager::render_layers_(PaneLayer front, PaneLayer back, bool withBackground) {
    auto bounds = window_size_();
    if (!bounds)
        return std::unexpected(std::move(bounds.error()));
    RectI const region{Vec2I(), *bounds};
    auto const scale = context_.interface_scale();
    auto order = displays_;
    if (withBackground && backgroundWidget_) {
        auto background = backgroundWidget_;
        background->set_position((*bounds - background->size()) / 2);
        if (auto rendered = background->render(region); !rendered)
            return rendered;
    }

    // Split rendering still consumes a scale change for all layers at once.
    // Finish fallible refreshes first so a retry cannot double-scale a prefix.
    if (prevInterfaceScale_ != scale) {
        for (auto const& display : *order) {
            if (display->attached && display->pane->active()) {
                if (auto refreshed = display->pane->refresh_background(); !refreshed)
                    return refreshed;
            }
        }
        auto const ratio = scale / prevInterfaceScale_;
        for (auto const& display : *order) {
            auto& pane = *display->pane;
            if (display->attached && pane.active())
                pane.set_position(Vec2I::round(Vec2F(pane.relative_position()) * ratio));
        }
        prevInterfaceScale_ = scale;
    }

    for (auto const& display : std::views::reverse(*order)) {
        if (!display->attached || display->layer < front || display->layer > back ||
            !display->pane->active())
            continue;
        auto& pane = *display->pane;
        auto offset = pane.anchor_offset();
        auto const anchor = pane.anchor();
        if (anchor != PaneAnchor::None && anchor != PaneAnchor::BottomLeft) {
            if (auto refreshed = pane.refresh_background(); !refreshed)
                return refreshed;
            offset += pane_anchor_base(anchor, *bounds, pane.size());
        }
        pane.set_drawing_offset(offset);
        if (display->attached) {
            if (auto rendered = pane.render(region); !rendered)
                return rendered;
        }
    }
    return context_.reset_interface_scissor_rect();
}

std::expected<void, StarException> PaneManager::update_tooltip_(float dt) {
    bool const expired = tooltipShowTimer_.tick(dt);
    if (!expired && !activeTooltip_)
        return {};

    auto parent = display_at_(tooltipLastMousePos_);
    if (expired || parent != tooltipParent_ ||
        vmag(Vec2F(tooltipInitialPosition_) - Vec2F(tooltipLastMousePos_)) > tooltipMouseoverRadius_) {
        tooltipShowTimer_.reset();
        if (activeTooltip_) {
            if (auto removed = dismiss_(activeTooltip_); !removed)
                return removed;
        }
        if (parent && parent->attached && !activeTooltip_) {
            auto tooltip = parent->pane->create_tooltip(tooltipLastMousePos_);
            if (!tooltip)
                return std::unexpected(std::move(tooltip.error()));
            if (*tooltip && parent->attached && !activeTooltip_)
                return display_(PaneLayer::Tooltip, std::move(*tooltip), {}, std::move(parent));
        }
        return {};
    }
    return position_tooltip_(*activeTooltip_->pane);
}

std::expected<void, StarException> PaneManager::position_tooltip_(Pane& tooltip) {
    auto width = context_.window_width();
    if (!width)
        return std::unexpected(std::move(width.error()));
    if (auto refreshed = tooltip.refresh_background(); !refreshed)
        return refreshed;
    auto const size = tooltip.size();
    auto const& mouse = tooltipLastMousePos_;
    auto const& offset = tooltipMouseOffset_;
    auto x = std::int64_t{mouse[0]} + offset[0];
    auto y = std::int64_t{mouse[1]} + offset[1] - size[1];
    if (x + size[0] > *width / context_.interface_scale())
        x = std::int64_t{mouse[0]} - offset[0] - size[0];
    if (y < 0)
        y = std::int64_t{mouse[1]} - offset[1];
    if (std::in_range<int>(x) && std::in_range<int>(y))
        tooltip.set_position({static_cast<int>(x), static_cast<int>(y)});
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
