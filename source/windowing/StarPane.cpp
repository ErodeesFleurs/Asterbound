import star.json_extra;
import std;
import star.json;
import star.strong_typedef;
import star.data_stream;
import star.bi_map;
import star.game_types;
import star.vector;
import star.casting;
import star.input_event;
import star.color;
import star.font;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.format;
import star.output_proxy;
import star.string;
import star.text;
import star.asset_path;
import star.listener;
import star.set;
import star.audio;
import star.map;
import star.lua;
import star.lua_converters;

import star.celestial_coordinate;
import star.quest_descriptor;
import star.item;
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
import star.pane;
import star.item_descriptor;
import star.item_recipe;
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
import star.widget_parsing;
import star.gui_reader;
import star.widget_lua_bindings;
import star.image_widget;

import star.item_database;

import star.random;
import star.algorithm;
namespace Star {

extern std::expected<EnumMap<PaneAnchor>, StarException> const PANE_ANCHOR_NAMES =
    EnumMap<PaneAnchor>::create({
        {PaneAnchor::None, "none"},
        {PaneAnchor::BottomLeft, "bottomLeft"},
        {PaneAnchor::BottomRight, "bottomRight"},
        {PaneAnchor::TopLeft, "topLeft"},
        {PaneAnchor::TopRight, "topRight"},
        {PaneAnchor::CenterBottom, "centerBottom"},
        {PaneAnchor::CenterTop, "centerTop"},
        {PaneAnchor::CenterLeft, "centerLeft"},
        {PaneAnchor::CenterRight, "centerRight"},
        {PaneAnchor::Center, "center"},
    });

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
    dragging = lockPosition = false;
    paneDismissed = true;
    centerOffset = Vec2I();
    paneAnchor = PaneAnchor::None;
    anchorOffset = Vec2I();
    visible = false;
    hasDisplayed = false;
}

std::expected<std::shared_ptr<Pane>, StarException> Pane::create(GuiContext& context) {
    auto pane = std::shared_ptr<Pane>(new Pane(context));
    auto initialized = pane->initialize_pane();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return pane;
}

std::expected<void, StarException> Pane::initialize_pane() {
    auto assets = context().root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto text = (*assets)->json("/interface.config:paneTextStyle");
    if (!text)
        return std::unexpected(std::move(text.error()));
    auto style = TextStyle::create(*text);
    if (!style)
        return std::unexpected(std::move(style.error()));
    auto iconJson = (*assets)->json("/interface.config:paneIconOffset");
    if (!iconJson)
        return std::unexpected(std::move(iconJson.error()));
    auto icon = json_to_vec2i(*iconJson);
    if (!icon)
        return std::unexpected(std::move(icon.error()));
    auto titleJson = (*assets)->json("/interface.config:paneTitleOffset");
    if (!titleJson)
        return std::unexpected(std::move(titleJson.error()));
    auto title = json_to_vec2i(*titleJson);
    if (!title)
        return std::unexpected(std::move(title.error()));
    auto subtitleJson = (*assets)->json("/interface.config:paneSubTitleOffset");
    if (!subtitleJson)
        return std::unexpected(std::move(subtitleJson.error()));
    auto subtitle = json_to_vec2i(*subtitleJson);
    if (!subtitle)
        return std::unexpected(std::move(subtitle.error()));
    auto titleColorJson = (*assets)->json("/interface.config:paneTitleColor");
    if (!titleColorJson)
        return std::unexpected(std::move(titleColorJson.error()));
    auto parsedTitleColor = json_to_color(*titleColorJson);
    if (!parsedTitleColor)
        return std::unexpected(std::move(parsedTitleColor.error()));
    auto subtitleColorJson = (*assets)->json("/interface.config:paneSubTitleColor");
    if (!subtitleColorJson)
        return std::unexpected(std::move(subtitleColorJson.error()));
    auto subtitleColor = json_to_color(*subtitleColorJson);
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
    if (paneTitleIcon)
        paneTitleIcon->set_parent(std::nullopt);
}

bool Pane::remove_child(Widget& member) {
    if (paneTitleIcon && std::addressof(*paneTitleIcon) == std::addressof(member)) {
        paneTitleIcon->set_parent(std::nullopt);
        paneTitleIcon.reset();
        return true;
    }
    return Widget::remove_child(member);
}

std::expected<void, StarException> Pane::dismissed() {
    std::optional<StarException> error;
    if (clickDown) {
        auto result = clickDown->mouse_out();
        if (!result)
            error = std::move(result.error());
    }
    clickDown.reset();
    if (mouseOver) {
        auto result = mouseOver->mouse_out();
        if (!result) {
            if (error)
                error = GuiException(Star::format("Pane dismissal also failed: {}",
                                                  Star::output_exception(ExceptionDiagnostic(
                                                                             result.error()),
                                                                         true)),
                                     ExceptionDiagnostic(*error));
            else
                error = std::move(result.error());
        }
    }
    mouseOver.reset();
    auto hidden = hide();
    if (!hidden) {
        if (error)
            error = GuiException(Star::format("Hiding dismissed pane also failed: {}",
                                              Star::output_exception(ExceptionDiagnostic(
                                                                         hidden.error()),
                                                                     true)),
                                 ExceptionDiagnostic(*error));
        else
            error = std::move(hidden.error());
    }
    paneDismissed = true;
    if (error)
        return std::unexpected(std::move(*error));
    return {};
}

void Pane::dismiss() {
    paneDismissed = true;
}

bool Pane::is_dismissed() const {
    return paneDismissed;
}

bool Pane::is_displayed() const {
    return !paneDismissed;
}

std::expected<bool, StarException> Pane::send_event(InputEvent const& event) {
    if (visible) {
        auto const mousePosition = widgetContext.mouse_position(event);
        auto const buttonDown = std::get_if<MouseButtonDownEvent>(&event);
        if (mousePosition) {
            Vec2I mousePos = *mousePosition;
            // First, handle preliminary mouse out / click up events
            if (mouseOver) {
                if (!mouseOver->in_member(mousePos) || !mouseOver->active()) {
                    auto result = mouseOver->mouse_out();
                    if (!result)
                        return std::unexpected(std::move(result.error()));
                    mouseOver.reset();
                }
            }

            if (std::holds_alternative<MouseButtonUpEvent>(event))
                clickDown.reset();

            std::shared_ptr<Widget> newClickDown;
            std::shared_ptr<Widget> newMouseOver;
            std::shared_ptr<Widget> newFocusWidget;

            List<std::shared_ptr<Widget>> validWidgets;
            // Take a snapshot before dispatch: a widget can change the child list
            // while handling the event.
            for (auto const& widget : std::views::reverse(members)) {
                if (widget->in_member(mousePos) && widget->active() && widget->interactive())
                    validWidgets.push_back(widget);
            }

            // Then, go through widgets in highest to lowest z-order and handle mouse
            // over, focus, and capture events.
            for (auto const& widget : validWidgets) {
                std::shared_ptr<Widget> topWidget = widget;
                std::shared_ptr<Widget> child = get_child_at(mousePos);
                if (child->active() && child->interactive()) {
                    if (buttonDown && (buttonDown->mouseButton == MouseButton::Left ||
                                       buttonDown->mouseButton == MouseButton::Right)) {
                        if (!newClickDown && buttonDown->mouseButton == MouseButton::Left)
                            newClickDown = child;

                        if (!newFocusWidget)
                            newFocusWidget = child;
                    }

                    if (!newMouseOver)
                        newMouseOver = child;
                }
            }

            if (clickDown != newClickDown)
                clickDown = newClickDown;

            if (mouseOver != newMouseOver) {
                if (mouseOver) {
                    auto result = mouseOver->mouse_out();
                    if (!result)
                        return std::unexpected(std::move(result.error()));
                }
                mouseOver = newMouseOver;
                if (mouseOver) {
                    auto result = clickDown == mouseOver ? mouseOver->mouse_return_still_down()
                                                         : mouseOver->mouse_over();
                    if (!result)
                        return std::unexpected(std::move(result.error()));
                }
            }

            if (newFocusWidget && focusWidget != newFocusWidget) {
                if (auto previousFocus = focusWidget) {
                    auto result = previousFocus->blur();
                    if (!result)
                        return std::unexpected(std::move(result.error()));
                }
                auto focused = newFocusWidget->focus();
                if (!focused)
                    return std::unexpected(std::move(focused.error()));
                focusWidget = newFocusWidget;
            }

            // Finally go through widgets in highest to lowest z-order and send the
            // raw event, stopping further processing if the widget consumes it.
            for (auto const& widget : validWidgets) {
                auto handled = widget->send_event(event);
                if (!handled)
                    return std::unexpected(std::move(handled.error()));
                if (*handled)
                    return true;
            }
        }

        if (buttonDown) {
            Vec2I mousePos = *widgetContext.mouse_position(event);
            if (in_drag_area(mousePos) && !lockPosition) {
                set_drag_active(true, mousePos);
                return true;
            }
            if (in_window(mousePos))
                return true;
        }

        if (focusWidget) {
            auto handled = focusWidget->send_event(event);
            if (!handled)
                return std::unexpected(std::move(handled.error()));
            if (*handled)
                return true;
        }
    }
    return false;
}

std::expected<void, StarException> Pane::cancel_pointer_input() {
    set_drag_active(false, {});
    clickDown.reset();
    mouseOver.reset();
    return Widget::cancel_pointer_input();
}

std::expected<void, StarException> Pane::set_focus(Widget const& focus) {
    if (focusWidget && std::addressof(*focusWidget) == std::addressof(focus))
        return {};
    auto child = child_ptr(focus);
    if (!child)
        return std::unexpected(
            GuiException("Cannot set focus on a widget which is not a child of this pane"));
    if (focusWidget) {
        auto blurred = focusWidget->blur();
        if (!blurred)
            return std::unexpected(std::move(blurred.error()));
    }
    focusWidget = std::move(child);
    return {};
}

void Pane::remove_focus(Widget const& focus) {
    if (focusWidget && std::addressof(*focusWidget) == std::addressof(focus))
        focusWidget.reset();
}

void Pane::remove_focus() {
    focusWidget.reset();
}

std::optional<std::reference_wrapper<Pane const>> Pane::window() const {
    return std::cref(*this);
}

std::optional<std::reference_wrapper<Pane>> Pane::window() {
    return std::ref(*this);
}

std::expected<void, StarException> Pane::update(float dt) {
    if (visible) {
        for (auto const& widget : members) {
            auto updated = widget->update(dt);
            if (!updated)
                return std::unexpected(std::move(updated.error()));
            auto focused = widget->has_focus();
            if (!focused)
                return std::unexpected(std::move(focused.error()));
            if ((focusWidget == widget) != *focused) {
                auto blurred = widget->blur();
                if (!blurred)
                    return std::unexpected(std::move(blurred.error()));
                focusWidget.reset();
            }
        }
    }
    return {};
}

std::expected<void, StarException> Pane::tick(float) {
    playingSounds.filter([](std::pair<String, std::shared_ptr<AudioInstance>> const& p) {
        return p.second->finished() == false;
    });
    return {};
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
    Vec2I delta = mousePosition - dragMouseOrigin;
    set_position(relative_position() + delta);
    dragMouseOrigin += delta;
}

bool Pane::in_window(Vec2I const& position) const {
    return screen_bound_rect().contains(position);
}

bool Pane::in_drag_area(Vec2I const& position) const {
    return in_window(position) &&
           (position[1] < (this->position()[1] + bgFooterSize[1]) ||
            position[1] > (this->position()[1] + (bgFooterSize[1] + bgBodySize[1])));
}

Vec2I Pane::cursor_relative_to_pane(Vec2I const& position) const {
    return position - this->position();
}

Vec2I Pane::center_offset() const {
    return centerOffset;
}

std::expected<void, StarException> Pane::set_bg(BGResult const& res) {
    return set_bg(res.header, res.body, res.footer);
}

std::expected<void, StarException> Pane::set_bg(String const& header, String const& body,
                                                String const& footer) {
    Vec2I headerSize, bodySize, footerSize;
    if (!header.empty()) {
        auto size = widgetContext.texture_size(header);
        if (!size)
            return std::unexpected(std::move(size.error()));
        headerSize = Vec2I(*size);
    }
    if (!body.empty()) {
        auto size = widgetContext.texture_size(body);
        if (!size)
            return std::unexpected(std::move(size.error()));
        bodySize = Vec2I(*size);
    }
    if (!footer.empty()) {
        auto size = widgetContext.texture_size(footer);
        if (!size)
            return std::unexpected(std::move(size.error()));
        footerSize = Vec2I(*size);
    }
    bgHeader = header;
    bgBody = body;
    bgFooter = footer;
    bgHeaderSize = headerSize;
    bgBodySize = bodySize;
    bgFooterSize = footerSize;
    set_size(Vec2I(std::max(std::max(headerSize[0], bodySize[0]), footerSize[0]),
                   headerSize[1] + bodySize[1] + footerSize[1]));
    return {};
}

Pane::BGResult Pane::get_bg() const {
    return {.header = bgHeader, .body = bgBody, .footer = bgFooter};
}

void Pane::lock_position() {
    lockPosition = true;
}

void Pane::unlock_position() {
    lockPosition = false;
}

std::expected<void, StarException> Pane::set_title(std::shared_ptr<Widget> icon,
                                                   String const& title, String const& subTitle) {
    auto result = set_title_icon(std::move(icon));
    if (!result)
        return std::unexpected(std::move(result.error()));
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
        auto shown = icon->show();
        if (!shown)
            return std::unexpected(std::move(shown.error()));
        if (auto previous = icon->parent())
            previous->get().remove_child(*icon);
    }
    if (paneTitleIcon)
        paneTitleIcon->set_parent(std::nullopt);
    if (icon)
        icon->set_parent(std::ref(*this));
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
    auto registerPaneCallback = [&]<typename Function>(String name, Function function)
    requires requires { typename FunctionTraits<Function>::ArgumentTypes; }
    {
        auto guarded = [owner = weak_from_this(), function = std::move(function)]<typename... Args>(
                           std::type_identity<std::tuple<Pane&, Args...>>) mutable {
            return [owner, function = std::move(function)](
                       Args... args) mutable -> std::invoke_result_t<Function&, Pane&, Args...> {
                auto pane = as<Pane>(owner.lock());
                if (!pane)
                    return std::unexpected(GuiException("Pane callback target no longer exists"));
                return std::invoke(function, *pane, std::forward<Args>(args)...);
            };
        }(std::type_identity<typename FunctionTraits<Function>::ArgumentTypes>{});
        return callbacks.register_callback(std::move(name), std::move(guarded));
    };

    auto toWidget =
        registerPaneCallback("toWidget",
                             [](Pane& pane) -> std::expected<LuaCallbacks, StarException> {
                                 return lua_bindings::make_widget_callbacks(pane.context(), pane,
                                                                            pane.reader());
                             });
    if (!toWidget)
        return std::unexpected(std::move(toWidget.error()));

    auto dismissCallback =
        registerPaneCallback("dismiss", [](Pane& pane) -> std::expected<void, StarException> {
            pane.dismiss();
            return {};
        });
    if (!dismissCallback)
        return std::unexpected(std::move(dismissCallback.error()));

    auto playSound =
        registerPaneCallback("playSound",
                             [](Pane& pane, String const& audio, std::optional<int> loops,
                                std::optional<float> volume) -> std::expected<void, StarException> {
                                 auto assets = pane.context().root().assets();
                                 if (!assets)
                                     return std::unexpected(std::move(assets.error()));
                                 auto sound = (*assets)->audio(audio);
                                 if (!sound)
                                     return std::unexpected(std::move(sound.error()));
                                 auto instance = AudioInstance::create(**sound);
                                 if (!instance)
                                     return std::unexpected(std::move(instance.error()));
                                 (*instance)->set_volume(volume.value_or(1.0));
                                 (*instance)->set_loops(loops.value_or(0));
                                 auto played = pane.context().play_audio(*instance);
                                 if (!played)
                                     return std::unexpected(std::move(played.error()));
                                 pane.playingSounds.push_back({audio, std::move(*instance)});
                                 return {};
                             });
    if (!playSound)
        return std::unexpected(std::move(playSound.error()));

    auto stopSounds =
        registerPaneCallback("stopAllSounds",
                             [](Pane& pane, std::optional<String> const& audio)
                                 -> std::expected<void, StarException> {
                                 pane.playingSounds.filter(
                                     [audio](std::pair<String,
                                                       std::shared_ptr<AudioInstance>> const& p) {
                                         if (!audio || p.first == *audio) {
                                             p.second->stop();
                                             return false;
                                         }
                                         return true;
                                     });
                                 return {};
                             });
    if (!stopSounds)
        return std::unexpected(std::move(stopSounds.error()));

    auto titleCallback =
        registerPaneCallback("setTitle",
                             [](Pane& pane, String const& title,
                                String const& subTitle) -> std::expected<void, StarException> {
                                 pane.set_title_string(title, subTitle);
                                 return {};
                             });
    if (!titleCallback)
        return std::unexpected(std::move(titleCallback.error()));

    auto titleIconCallback =
        registerPaneCallback("setTitleIcon",
                             [](Pane& pane,
                                String const& image) -> std::expected<void, StarException> {
                                 if (auto icon = as<ImageWidget>(pane.title_icon()))
                                     return icon->set_image(image);
                                 return {};
                             });
    if (!titleIconCallback)
        return std::unexpected(std::move(titleIconCallback.error()));

    auto getPosition =
        registerPaneCallback("getPosition", [](Pane& pane) -> std::expected<Vec2I, StarException> {
            return pane.relative_position();
        });
    if (!getPosition)
        return std::unexpected(std::move(getPosition.error()));
    auto setPositionCallback =
        registerPaneCallback("setPosition",
                             [](Pane& pane,
                                Vec2I const& position) -> std::expected<void, StarException> {
                                 pane.set_position(position);
                                 return {};
                             });
    if (!setPositionCallback)
        return std::unexpected(std::move(setPositionCallback.error()));
    auto getSize =
        registerPaneCallback("getSize", [](Pane& pane) -> std::expected<Vec2I, StarException> {
            return pane.size();
        });
    if (!getSize)
        return std::unexpected(std::move(getSize.error()));
    auto setSizeCallback =
        registerPaneCallback("setSize",
                             [](Pane& pane,
                                Vec2I const& size) -> std::expected<void, StarException> {
                                 pane.set_size(size);
                                 return {};
                             });
    if (!setSizeCallback)
        return std::unexpected(std::move(setSizeCallback.error()));
    auto setBackground =
        registerPaneCallback("setBackground",
                             [](Pane& pane, String const& header, std::optional<String> const& body,
                                std::optional<String> const& footer) {
                                 return pane.set_bg(header, body.value_or(""), footer.value_or(""));
                             });
    if (!setBackground)
        return std::unexpected(std::move(setBackground.error()));
    auto setScissoring =
        registerPaneCallback("setScissoringEnabled",
                             [](Pane& pane, bool enabled) -> std::expected<void, StarException> {
                                 if (enabled)
                                     pane.enable_scissoring();
                                 else
                                     pane.disable_scissoring();
                                 return {};
                             });
    if (!setScissoring)
        return std::unexpected(std::move(setScissoring.error()));

    auto addWidget =
        registerPaneCallback("addWidget",
                             [](Pane& pane, Json const& config,
                                std::optional<String> const& widgetName)
                                 -> std::expected<std::optional<LuaCallbacks>, StarException> {
                                 String name = widgetName.value_or(
                                     Star::to_string(pane.context().root().random().next_u64()));
                                 auto guiReader = pane.reader();
                                 auto widget = guiReader->make_single(name, config);
                                 if (!widget)
                                     return std::unexpected(std::move(widget.error()));
                                 if (!*widget)
                                     return std::optional<LuaCallbacks>{};
                                 auto added = pane.add_child(name, *widget);
                                 if (!added)
                                     return std::unexpected(std::move(added.error()));
                                 auto bindings =
                                     lua_bindings::make_widget_callbacks(pane.context(), **widget,
                                                                         guiReader);
                                 if (!bindings) {
                                     pane.remove_child(**widget);
                                     return std::unexpected(std::move(bindings.error()));
                                 }
                                 return std::optional<LuaCallbacks>(std::move(*bindings));
                             });
    if (!addWidget)
        return std::unexpected(std::move(addWidget.error()));

    auto removeWidget =
        registerPaneCallback("removeWidget",
                             [](Pane& pane,
                                String const& name) -> std::expected<bool, StarException> {
                                 return pane.remove_child(name);
                             });
    if (!removeWidget)
        return std::unexpected(std::move(removeWidget.error()));
    auto scale =
        registerPaneCallback("scale", [](Pane& pane) -> std::expected<float, StarException> {
            return pane.context().interface_scale();
        });
    if (!scale)
        return std::unexpected(std::move(scale.error()));
    auto displayedCallback =
        registerPaneCallback("isDisplayed", [](Pane& pane) -> std::expected<bool, StarException> {
            return pane.is_displayed();
        });
    if (!displayedCallback)
        return std::unexpected(std::move(displayedCallback.error()));
    auto focusCallback =
        registerPaneCallback("hasFocus", [](Pane& pane) { return pane.has_focus(); });
    if (!focusCallback)
        return std::unexpected(std::move(focusCallback.error()));
    auto showCallback = registerPaneCallback("show", [](Pane& pane) { return pane.show(); });
    if (!showCallback)
        return std::unexpected(std::move(showCallback.error()));
    auto hideCallback = registerPaneCallback("hide", [](Pane& pane) { return pane.hide(); });
    if (!hideCallback)
        return std::unexpected(std::move(hideCallback.error()));
    auto anchorCallback =
        registerPaneCallback("anchor", [](Pane& pane) -> std::expected<String, StarException> {
            if (!PANE_ANCHOR_NAMES)
                return std::unexpected(PANE_ANCHOR_NAMES.error());
            auto name = PANE_ANCHOR_NAMES->get_right(pane.anchor());
            if (!name)
                return std::unexpected(std::move(name.error()));
            return name->get();
        });
    if (!anchorCallback)
        return std::unexpected(std::move(anchorCallback.error()));
    auto setAnchorCallback =
        registerPaneCallback("setAnchor",
                             [](Pane& pane,
                                String const& name) -> std::expected<void, StarException> {
                                 if (!PANE_ANCHOR_NAMES)
                                     return std::unexpected(PANE_ANCHOR_NAMES.error());
                                 auto value = PANE_ANCHOR_NAMES->get_left(name);
                                 if (!value)
                                     return std::unexpected(std::move(value.error()));
                                 pane.set_anchor(value->get());
                                 return {};
                             });
    if (!setAnchorCallback)
        return std::unexpected(std::move(setAnchorCallback.error()));
    auto getOffset =
        registerPaneCallback("anchorOffset", [](Pane& pane) -> std::expected<Vec2I, StarException> {
            return pane.anchor_offset();
        });
    if (!getOffset)
        return std::unexpected(std::move(getOffset.error()));
    auto setOffset =
        registerPaneCallback("setAnchorOffset",
                             [](Pane& pane, Vec2I offset) -> std::expected<void, StarException> {
                                 pane.set_anchor_offset(offset);
                                 return {};
                             });
    if (!setOffset)
        return std::unexpected(std::move(setOffset.error()));
    auto getScreenPosition =
        registerPaneCallback("getScreenPosition",
                             [](Pane& pane) -> std::expected<Vec2I, StarException> {
                                 auto window = pane.widgetContext.window_interface_size();
                                 if (!window)
                                     return std::unexpected(std::move(window.error()));
                                 Vec2I offset =
                                     pane.anchor_offset() +
                                     pane_anchor_base(pane.anchor(), Vec2I(*window), pane.size());
                                 return offset + pane.relative_position();
                             });
    if (!getScreenPosition)
        return std::unexpected(std::move(getScreenPosition.error()));

    auto setScreenPosition =
        registerPaneCallback("setScreenPosition",
                             [](Pane& pane, Vec2I screenPos) -> std::expected<void, StarException> {
                                 auto window = pane.widgetContext.window_interface_size();
                                 if (!window)
                                     return std::unexpected(std::move(window.error()));
                                 Vec2I offset =
                                     pane.anchor_offset() +
                                     pane_anchor_base(pane.anchor(), Vec2I(*window), pane.size());

                                 pane.set_position(screenPos - offset);
                                 return {};
                             });
    if (!setScreenPosition)
        return std::unexpected(std::move(setScreenPosition.error()));

    return callbacks;
}

std::shared_ptr<GuiReader> Pane::reader() {
    return std::make_shared<GuiReader>(this->context());
}

std::expected<void, StarException> Pane::render_impl() {
    if (!bgFooter.empty()) {
        auto drawn = widgetContext.draw_interface_quad(bgFooter, Vec2F(position()));
        if (!drawn)
            return std::unexpected(std::move(drawn.error()));
    }
    if (!bgBody.empty()) {
        auto drawn = widgetContext.draw_interface_quad(bgBody, Vec2F(position()) +
                                                                   Vec2F(0, bgFooterSize[1]));
        if (!drawn)
            return std::unexpected(std::move(drawn.error()));
    }
    if (!bgHeader.empty()) {
        auto headerPos = Vec2F(position()) + Vec2F(0, bgFooterSize[1] + bgBodySize[1]);
        auto header = widgetContext.draw_interface_quad(bgHeader, headerPos);
        if (!header)
            return std::unexpected(std::move(header.error()));
        if (paneTitleIcon) {
            paneTitleIcon->set_position(Vec2I(0, bgFooterSize[1] + bgBodySize[1]) + iconOffset);
            auto rendered = paneTitleIcon->render(drawingArea);
            auto reset = widgetContext.reset_interface_scissor_rect();
            if (!rendered && !reset)
                return std::unexpected(
                    GuiException(Star::format("Restoring pane scissor also failed: {}",
                                              Star::output_exception(ExceptionDiagnostic(
                                                                         reset.error()),
                                                                     true)),
                                 ExceptionDiagnostic(rendered.error())));
            if (!rendered)
                return std::unexpected(std::move(rendered.error()));
            if (!reset)
                return std::unexpected(std::move(reset.error()));
        }
        auto style = widgetContext.set_text_style(textStyle);
        if (!style)
            return std::unexpected(std::move(style.error()));
        auto drawTitles = [&]() -> std::expected<void, StarException> {
            auto color = widgetContext.set_font_color(titleColor.to_rgba());
            if (!color)
                return std::unexpected(std::move(color.error()));
            auto mode = widgetContext.set_font_mode(FontMode::Shadow);
            if (!mode)
                return std::unexpected(std::move(mode.error()));
            auto title =
                widgetContext.render_interface_text(paneTitle, {headerPos + Vec2F(titleOffset)});
            if (!title)
                return std::unexpected(std::move(title.error()));
            auto subtitleColor = widgetContext.set_font_color(subTitleColor.to_rgba());
            if (!subtitleColor)
                return std::unexpected(std::move(subtitleColor.error()));
            auto subtitle =
                widgetContext.render_interface_text(paneSubTitle,
                                                    {headerPos + Vec2F(subTitleOffset)});
            if (!subtitle)
                return std::unexpected(std::move(subtitle.error()));
            return {};
        };
        auto drawn = drawTitles();
        auto cleared = widgetContext.clear_text_style();
        if (!drawn && !cleared)
            return std::unexpected(
                GuiException(Star::format("Clearing pane text style also failed: {}",
                                          Star::output_exception(ExceptionDiagnostic(
                                                                     cleared.error()),
                                                                 true)),
                             ExceptionDiagnostic(drawn.error())));
        if (!drawn)
            return std::unexpected(std::move(drawn.error()));
        if (!cleared)
            return std::unexpected(std::move(cleared.error()));
    }
    return {};
}

}  // namespace Star
