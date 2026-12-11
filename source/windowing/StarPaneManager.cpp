import std;
import star.format;
import star.json;
import star.json_extra;
import star.game_types;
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
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.string;
import star.text;
import star.asset_path;
import star.listener;
import star.set;
import star.audio;
import star.map;
import star.ordered_map;
import star.game_types;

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
import star.pane;
import star.game_timers;
import star.pane_manager;

import star.matrix3;
import star.algorithm;
namespace Star {

extern std::expected<EnumMap<PaneLayer>, StarException> const PANE_LAYER_NAMES =
    EnumMap<PaneLayer>::create({{PaneLayer::Tooltip, "Tooltip"},
                                {PaneLayer::ModalWindow, "ModalWindow"},
                                {PaneLayer::Window, "Window"},
                                {PaneLayer::Hud, "Hud"},
                                {PaneLayer::World, "World"},
                                {PaneLayer::Background, "Background"}});

PaneManager::PaneManager(GuiContext& context)
    : context_(context),
      prevInterfaceScale_(1),
      tooltipMouseoverRadius_(0) {}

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

std::expected<void, StarException> PaneManager::display_pane(PaneLayer paneLayer,
                                                             std::shared_ptr<Pane> const& pane,
                                                             DismissCallback onDismiss) {
    if (!displayedPanes_[paneLayer].insert_front(pane, std::move(onDismiss)).second)
        return std::unexpected(GuiException("Pane displayed twice in PaneManager::displayPane"));

    if (!pane->has_displayed() && pane->anchor() == PaneAnchor::None) {
        auto size = window_size_();
        if (!size)
            return std::unexpected(std::move(size.error()));
        pane->set_position(Vec2I((*size - pane->size()) / 2) + pane->center_offset());  // center it
    }

    return pane->displayed();
}

bool PaneManager::is_displayed(std::shared_ptr<Pane> const& pane) const {
    for (auto const& layerPair : displayedPanes_) {
        if (layerPair.second.contains(pane))
            return true;
    }

    return false;
}

std::expected<void, StarException> PaneManager::dismiss_pane(std::shared_ptr<Pane> const& pane) {
    auto dismissed = dismiss_(pane);
    if (!dismissed)
        return std::unexpected(std::move(dismissed.error()));
    if (!*dismissed)
        return std::unexpected(GuiException("No such pane in PaneManager::dismissPane"));
    return {};
}

std::expected<void, StarException>
PaneManager::dismiss_all_panes(Set<PaneLayer> const& paneLayers) {
    for (auto const& paneLayer : paneLayers) {
        for (auto const& panePair : auto(displayedPanes_[paneLayer])) {
            auto dismissed = dismiss_(panePair.first);
            if (!dismissed)
                return std::unexpected(std::move(dismissed.error()));
        }
    }
    return {};
}

std::expected<void, StarException> PaneManager::dismiss_all_panes() {
    for (auto const& layerPair : auto(displayedPanes_)) {
        for (auto const& panePair : layerPair.second) {
            auto dismissed = dismiss_(panePair.first);
            if (!dismissed)
                return std::unexpected(std::move(dismissed.error()));
        }
    }
    return {};
}

std::shared_ptr<Pane> PaneManager::top_pane(Set<PaneLayer> const& paneLayers) const {
    for (auto const& layerPair : displayedPanes_) {
        if (paneLayers.contains(layerPair.first) && !layerPair.second.empty())
            return layerPair.second.begin()->first;
    }
    return {};
}

std::shared_ptr<Pane> PaneManager::top_pane() const {
    for (auto const& layerPair : displayedPanes_) {
        if (!layerPair.second.empty())
            return layerPair.second.begin()->first;
    }
    return {};
}

std::expected<void, StarException> PaneManager::bring_to_top(std::shared_ptr<Pane> const& pane) {
    for (auto& layerPair : displayedPanes_) {
        if (layerPair.second.contains(pane))
            return layerPair.second.move_to_front(pane);
    }

    return std::unexpected(GuiException("Pane was not displayed in PaneManager::bringToTop"));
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
    for (auto const& layerPair : displayedPanes_) {
        if (!paneLayers.contains(layerPair.first))
            continue;

        for (auto const& panePair : layerPair.second) {
            if (panePair.first->interactive() && panePair.first->in_window(position) &&
                panePair.first->active())
                return panePair.first;
        }
    }

    return {};
}

std::shared_ptr<Pane> PaneManager::get_pane_at(Vec2I const& position) const {
    for (auto const& layerPair : displayedPanes_) {
        for (auto const& panePair : layerPair.second) {
            if (panePair.first != activeTooltip_ && panePair.first->interactive() &&
                panePair.first->in_window(position) && panePair.first->active())
                return panePair.first;
        }
    }

    return {};
}

List<std::shared_ptr<Pane>> PaneManager::get_all_panes() {
    List<std::shared_ptr<Pane>> list;
    for (auto const& layerPair : displayedPanes_) {
        for (auto const& panePair : layerPair.second) {
            if (panePair.first != activeTooltip_ && panePair.first->active())
                list.push_back(panePair.first);
        }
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

    for (auto& layerPair : displayedPanes_) {
        for (auto it = layerPair.second.begin(); it != layerPair.second.end();) {
            auto matches = func(it->first);
            if (!matches)
                return std::unexpected(std::move(matches.error()));
            if (!*matches) {
                ++it;
                continue;
            }
            auto dismissed = it->first->dismissed();
            if (!dismissed)
                return std::unexpected(std::move(dismissed.error()));
            if (it->second) {
                auto notified = it->second(it->first);
                if (!notified)
                    return std::unexpected(std::move(notified.error()));
            }
            it = layerPair.second.erase(it);
        }
    }
    return {};
}

std::expected<std::shared_ptr<Pane>, StarException> PaneManager::keyboard_captured_pane() const {
    for (auto const& layerPair : displayedPanes_) {
        for (auto const& panePair : layerPair.second) {
            if (!panePair.first->interactive())
                continue;
            auto capturer = panePair.first->keyboard_capturer();
            if (!capturer)
                return std::unexpected(std::move(capturer.error()));
            if (*capturer)
                return panePair.first;
        }
    }

    return std::shared_ptr<Pane>{};
}

std::expected<std::shared_ptr<Widget>, StarException>
PaneManager::keyboard_captured_widget() const {
    for (auto const& layerPair : displayedPanes_) {
        for (auto const& panePair : layerPair.second) {
            if (!panePair.first->interactive())
                continue;
            auto capturer = panePair.first->keyboard_capturer();
            if (!capturer)
                return std::unexpected(std::move(capturer.error()));
            if (*capturer)
                return std::move(*capturer);
        }
    }

    return std::shared_ptr<Widget>{};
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
    auto captured = keyboard_captured_pane();
    if (!captured)
        return std::unexpected(std::move(captured.error()));
    if (*captured)
        return List<std::shared_ptr<Pane>>{*captured};
    List<std::shared_ptr<Pane>> targets;
    for (auto const& layer : displayedPanes_) {
        for (auto const& entry : layer.second) {
            if (!entry.first->interactive())
                continue;
            targets.push_back(entry.first);
            if (layer.first == PaneLayer::ModalWindow)
                return targets;
        }
    }
    return targets;
}

std::expected<bool, StarException> PaneManager::send_input_event(InputEvent const& event) {
    if (std::holds_alternative<MouseMoveEvent>(event)) {
        tooltipLastMousePos_ = *context_.mouse_position(event);

        for (auto const& layerPair : displayedPanes_) {
            for (auto const& panePair : layerPair.second) {
                if (panePair.first->interactive() && panePair.first->drag_active()) {
                    panePair.first->drag(*context_.mouse_position(event));
                    return true;
                }
            }
        }
    }

    if (std::holds_alternative<MouseButtonDownEvent>(event)) {
        tooltipShowTimer_.reset();
        if (activeTooltip_) {
            auto dismissed = dismiss_(activeTooltip_);
            if (!dismissed)
                return std::unexpected(std::move(dismissed.error()));
            activeTooltip_.reset();
            tooltipParentPane_.reset();
            tooltipShowTimer_.reset();
        }
    }

    if (std::holds_alternative<MouseButtonUpEvent>(event)) {
        for (auto const& layerPair : displayedPanes_) {
            for (auto const& panePair : layerPair.second) {
                if (panePair.first->interactive() && panePair.first->drag_active()) {
                    panePair.first->set_drag_active(false, {});
                    return true;
                }
            }
        }
    }

    // The gui close event can only be intercepted by a pane that has captured
    // the keyboard otherwise it will always be used to close first before being
    // a normal event. This is so a window can control its own closing if it
    // really needs to (like the keybindings window).
    if (std::holds_alternative<KeyDownEvent>(event) &&
        context_.actions(event).contains(InterfaceAction::GuiClose)) {
        for (auto const& layerPair : displayedPanes_) {
            if (layerPair.first != PaneLayer::ModalWindow && layerPair.first != PaneLayer::Window)
                continue;
            for (auto const& panePair : layerPair.second) {
                if (!panePair.first->interactive())
                    continue;
                auto capturer = panePair.first->keyboard_capturer();
                if (!capturer)
                    return std::unexpected(std::move(capturer.error()));
                if (*capturer) {
                    auto mode = (*capturer)->keyboard_capture_mode();
                    if (!mode)
                        return std::unexpected(std::move(mode.error()));
                    if (*mode == KeyboardCaptureMode::KeyEvents) {
                        auto handled = panePair.first->send_event(event);
                        if (!handled || *handled)
                            return handled;
                    }
                }
                auto dismissed = dismiss_(panePair.first);
                if (!dismissed)
                    return std::unexpected(std::move(dismissed.error()));
                return true;
            }
        }
    }

    // If there is a pane that has captured the keyboard, keyboard events will
    // ONLY be sent to it.
    auto keyCapturePane = keyboard_captured_pane();
    if (!keyCapturePane)
        return std::unexpected(std::move(keyCapturePane.error()));
    if (*keyCapturePane &&
        (std::holds_alternative<KeyDownEvent>(event) || std::holds_alternative<KeyUpEvent>(event) ||
         std::holds_alternative<TextInputEvent>(event)))
        return (*keyCapturePane)->send_event(event);

    bool foundModal = false;
    for (auto& layerPair : displayedPanes_) {
        for (auto const& panePair : auto(layerPair.second)) {
            if (!panePair.first->interactive())
                continue;
            auto consumed = panePair.first->send_event(event);
            if (!consumed)
                return std::unexpected(std::move(consumed.error()));
            if (*consumed) {
                if (std::holds_alternative<MouseButtonDownEvent>(event) &&
                    (layerPair.first == PaneLayer::Window ||
                     layerPair.first == PaneLayer::ModalWindow)) {
                    auto raised = layerPair.second.move_to_front(panePair.first);
                    if (!raised)
                        return std::unexpected(std::move(raised.error()));
                }
                return true;
            }
            // If any modal windows are shown, Only the first modal window should
            // have a chance to consume the input event and all other panes below it
            // including different layers should ignore it.
            if (layerPair.first == PaneLayer::ModalWindow) {
                foundModal = true;
                break;
            }
        }
        if (foundModal)
            break;
    }

    return false;
}

std::expected<void, StarException> PaneManager::cancel_pointer_input() {
    for (auto const& pane : get_all_panes())
        if (auto reset = pane->cancel_pointer_input(); !reset)
            return reset;
    return {};
}

std::expected<void, StarException> PaneManager::render() {
    auto bounds = window_size_();
    if (!bounds)
        return std::unexpected(std::move(bounds.error()));
    if (backgroundWidget_) {
        auto size = backgroundWidget_->size();
        backgroundWidget_->set_position(
            Vec2I(((*bounds)[0] - size[0]) / 2, ((*bounds)[1] - size[1]) / 2));
        auto rendered = backgroundWidget_->render(RectI(Vec2I(), *bounds));
        if (!rendered)
            return std::unexpected(std::move(rendered.error()));
    }
    return render_layers(PaneLayer::Tooltip, PaneLayer::Background);
}

std::expected<void, StarException> PaneManager::render_layers(PaneLayer front, PaneLayer back) {
    auto bounds = window_size_();
    if (!bounds)
        return std::unexpected(std::move(bounds.error()));

    // A split render must not let its first phase consume a scale change before
    // panes in later phases have had their relative positions adjusted.
    if (prevInterfaceScale_ != context_.interface_scale()) {
        for (auto const& layerPair : displayedPanes_) {
            for (auto const& panePair : layerPair.second) {
                if (!panePair.first->active())
                    continue;
                auto position =
                    calculate_new_interface_position_(panePair.first, context_.interface_scale() /
                                                                          prevInterfaceScale_);
                if (!position)
                    return std::unexpected(std::move(position.error()));
                panePair.first->set_position(*position);
            }
        }
        prevInterfaceScale_ = context_.interface_scale();
    }

    for (auto const& layerPair : std::views::reverse(displayedPanes_)) {
        if (layerPair.first < front || layerPair.first > back)
            continue;
        for (auto const& panePair : std::views::reverse(layerPair.second)) {
            if (panePair.first->active()) {
                auto offset = calculate_pane_offset_(panePair.first);
                if (!offset)
                    return std::unexpected(std::move(offset.error()));
                panePair.first->set_drawing_offset(*offset);
                auto rendered = panePair.first->render(RectI(Vec2I(), *bounds));
                if (!rendered)
                    return std::unexpected(std::move(rendered.error()));
            }
        }
    }

    auto reset = context_.reset_interface_scissor_rect();
    if (!reset)
        return std::unexpected(std::move(reset.error()));
    prevInterfaceScale_ = context_.interface_scale();
    return {};
}

std::expected<void, StarException> PaneManager::update(float dt) {
    auto newTooltipParentPane = get_pane_at(tooltipLastMousePos_);

    bool updateTooltip = tooltipShowTimer_.tick(dt) ||
                         (activeTooltip_ && (vmag(tooltipInitialPosition_ - tooltipLastMousePos_) >
                                                 tooltipMouseoverRadius_ ||
                                             tooltipParentPane_ != newTooltipParentPane ||
                                             !tooltipParentPane_->in_window(tooltipLastMousePos_)));

    if (updateTooltip) {
        if (activeTooltip_) {
            auto dismissed = dismiss_(activeTooltip_);
            if (!dismissed)
                return std::unexpected(std::move(dismissed.error()));
            activeTooltip_.reset();
            tooltipParentPane_.reset();
        }

        tooltipShowTimer_.reset();
        if (newTooltipParentPane) {
            auto tooltip = newTooltipParentPane->create_tooltip(tooltipLastMousePos_);
            if (!tooltip)
                return std::unexpected(std::move(tooltip.error()));
            if (*tooltip) {
                activeTooltip_ = std::move(*tooltip);
                tooltipParentPane_ = std::move(newTooltipParentPane);
                tooltipInitialPosition_ = tooltipLastMousePos_;
                auto displayed = display_pane(PaneLayer::Tooltip, activeTooltip_, {});
                if (!displayed)
                    return std::unexpected(std::move(displayed.error()));
            }
        }
    }

    if (activeTooltip_) {
        Vec2I offsetDirection = Vec2I::filled(1);
        Vec2I offsetAdjust = Vec2I();

        auto width = context_.window_width();
        if (!width)
            return std::unexpected(std::move(width.error()));
        if (tooltipLastMousePos_[0] + tooltipMouseOffset_[0] + activeTooltip_->size()[0] >
            static_cast<int>(*width) / context_.interface_scale()) {
            offsetDirection[0] = -1;
            offsetAdjust[0] = -activeTooltip_->size()[0];
        }

        if (tooltipLastMousePos_[1] + tooltipMouseOffset_[1] - activeTooltip_->size()[1] < 0)
            offsetDirection[1] = -1;
        else
            offsetAdjust[1] = -activeTooltip_->size()[1];

        activeTooltip_->set_position(
            tooltipLastMousePos_ +
            (offsetAdjust + tooltipMouseOffset_.piecewise_multiply(offsetDirection)));
    }

    for (auto const& layerPair : displayedPanes_) {
        for (auto const& panePair : auto(layerPair.second)) {
            if (panePair.first->is_dismissed()) {
                auto dismissed = dismiss_(panePair.first);
                if (!dismissed)
                    return std::unexpected(std::move(dismissed.error()));
            }
        }
    }

    for (auto const& layerPair : std::views::reverse(displayedPanes_)) {
        for (auto const& panePair : std::views::reverse(layerPair.second)) {
            auto ticked = panePair.first->tick(dt);
            if (!ticked)
                return std::unexpected(std::move(ticked.error()));
            if (panePair.first->active()) {
                auto updated = panePair.first->update(dt);
                if (!updated)
                    return std::unexpected(std::move(updated.error()));
            }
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

std::expected<Vec2I, StarException>
PaneManager::calculate_pane_offset_(std::shared_ptr<Pane> const& pane) const {
    auto anchor = pane->anchor();
    if (anchor == PaneAnchor::None || anchor == PaneAnchor::BottomLeft)
        return pane->anchor_offset();
    auto bounds = window_size_();
    if (!bounds)
        return std::unexpected(std::move(bounds.error()));
    return pane->anchor_offset() + pane_anchor_base(anchor, *bounds, pane->size());
}

std::expected<Vec2I, StarException>
PaneManager::calculate_new_interface_position_(std::shared_ptr<Pane> const& pane,
                                               float interfaceScaleRatio) const {
    Vec2F position(pane->relative_position());
    Vec2F size(pane->size());
    Mat3F scale;
    switch (pane->anchor()) {
        case PaneAnchor::None:
            {
                auto bounds = window_size_();
                if (!bounds)
                    return std::unexpected(std::move(bounds.error()));
                scale = Mat3F::scaling(interfaceScaleRatio, Vec2F(*bounds) / 2);
                break;
            }
        case PaneAnchor::BottomLeft:
            scale = Mat3F::scaling(interfaceScaleRatio);
            break;
        case PaneAnchor::BottomRight:
            scale = Mat3F::scaling(interfaceScaleRatio, {size[0], 0});
            break;
        case PaneAnchor::TopLeft:
            scale = Mat3F::scaling(interfaceScaleRatio, {0, size[1]});
            break;
        case PaneAnchor::TopRight:
            scale = Mat3F::scaling(interfaceScaleRatio, size);
            break;
        case PaneAnchor::CenterTop:
            scale = Mat3F::scaling(interfaceScaleRatio, {size[0] / 2, size[1]});
            break;
        case PaneAnchor::CenterBottom:
            scale = Mat3F::scaling(interfaceScaleRatio, {size[0] / 2, 0});
            break;
        case PaneAnchor::CenterLeft:
            scale = Mat3F::scaling(interfaceScaleRatio, {0, size[1] / 2});
            break;
        case PaneAnchor::CenterRight:
            scale = Mat3F::scaling(interfaceScaleRatio, {size[0], size[1] / 2});
            break;
        case PaneAnchor::Center:
            scale = Mat3F::scaling(interfaceScaleRatio, size / 2);
            break;
        default:
            {
                auto bounds = window_size_();
                if (!bounds)
                    return std::unexpected(std::move(bounds.error()));
                scale = Mat3F::scaling(interfaceScaleRatio, Vec2F(*bounds) / 2);
            }
    }
    return Vec2I::round(scale.transform_direction(Vec2F(position)));
}

std::expected<bool, StarException> PaneManager::dismiss_(std::shared_ptr<Pane> const& pane) {
    bool dismissed = false;
    for (auto& layerPair : displayedPanes_) {
        if (auto panePair = layerPair.second.try_extract_entry(pane)) {
            dismissed = true;
            auto hidden = panePair->first->dismissed();
            if (!hidden)
                return std::unexpected(std::move(hidden.error()));
            if (panePair->second) {
                auto notified = panePair->second(pane);
                if (!notified)
                    return std::unexpected(std::move(notified.error()));
            }
        }
    }

    return dismissed;
}

}  // namespace Star
