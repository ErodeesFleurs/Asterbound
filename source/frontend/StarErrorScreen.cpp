import std;
import star.format;
import star.json;
import star.json_extra;
import star.vector;
import star.string;
import star.input_event;
import star.data_stream;
import star.color;
import star.list;
import star.image_processing;
import star.hash;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.casting;
import star.font;
import star.bi_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.text;
import star.listener;
import star.game_types;
import star.set;
import star.audio;
import star.map;
import star.ordered_map;

import star.drawable;

import star.animation;

import star.interface_cursor;

import star.error_screen;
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
import star.asset_texture_group;
import star.drawable_painter;
import star.gui_types;
import star.key_bindings;
import star.mixer;
import star.gui_context;
import star.widget;
import star.widget_parsing;
import star.gui_reader;
import star.pane;
import star.game_timers;
import star.pane_manager;
import star.label_widget;

namespace Star {

ErrorScreen::ErrorScreen(GuiContext& context) : guiContext_(context), accepted_(true) {}

std::expected<std::shared_ptr<ErrorScreen>, StarException>
ErrorScreen::create(GuiContext& context) {
    auto screen = std::shared_ptr<ErrorScreen>(new ErrorScreen(context));
    auto cursor = InterfaceCursor::create(context);
    if (!cursor)
        return std::unexpected(std::move(cursor.error()));
    screen->cursor_ = std::move(*cursor);
    auto manager = PaneManager::create(context);
    if (!manager)
        return std::unexpected(std::move(manager.error()));
    screen->paneManager_ = std::move(*manager);
    auto assets = context.root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto pane = Pane::create(context);
    if (!pane)
        return std::unexpected(std::move(pane.error()));
    screen->errorPane_ = std::move(*pane);
    GuiReader reader(context);
    reader.register_callback("btnOk",
                             [screenRef = std::ref(*screen)](
                                 Widget&) -> std::expected<void, StarException> {
                                 screenRef.get().accepted_ = true;
                                 return {};
                             });
    auto layout = (*assets)->json("/interface/windowconfig/error.config:paneLayout");
    if (!layout)
        return std::unexpected(std::move(layout.error()));
    auto constructed = reader.construct(*layout, *screen->errorPane_);
    if (!constructed)
        return std::unexpected(std::move(constructed.error()));
    return screen;
}

std::expected<void, StarException> ErrorScreen::set_message(String const& errorMessage) {
    auto label = errorPane_->fetch_child<LabelWidget>("labelError");
    if (!label)
        return std::unexpected(std::move(label.error()));
    if (!*label)
        return std::unexpected(GUIBuilderException("Missing error message label"));
    auto text = (*label)->set_text(errorMessage);
    if (!text)
        return std::unexpected(std::move(text.error()));
    accepted_ = false;
    if (!paneManager_->is_displayed(errorPane_)) {
        return paneManager_->display_pane(PaneLayer::Window, errorPane_,
                                          [this](std::shared_ptr<Pane> const&)
                                              -> std::expected<void, StarException> {
                                              accepted_ = true;
                                              return {};
                                          });
    }
    return {};
}

bool ErrorScreen::accepted() {
    return accepted_;
}

std::expected<void, StarException> ErrorScreen::render() {
    return paneManager_->render();
}

std::expected<bool, StarException> ErrorScreen::handle_input_event(InputEvent const& event) {
    if (std::holds_alternative<MouseMoveEvent>(event))
        cursorScreenPos_ = Vec2I(std::get<MouseMoveEvent>(event).mousePosition);

    return paneManager_->send_input_event(event);
}

std::expected<void, StarException> ErrorScreen::cancel_pointer_input() {
    return paneManager_->cancel_pointer_input();
}

std::expected<void, StarException> ErrorScreen::update(float dt) {
    auto updated = paneManager_->update(dt);
    if (!updated)
        return std::unexpected(std::move(updated.error()));
    return cursor_->update(dt);
}

std::expected<void, StarException> ErrorScreen::render_cursor_() {
    Vec2F cursorPos(cursorScreenPos_);
    Vec2I cursorSize = cursor_->size();
    Vec2I cursorOffset = cursor_->offset();
    float cursorScale = cursor_->scale(interface_scale_());
    auto cursorDrawable = cursor_->drawable();
    if (!cursorDrawable)
        return std::unexpected(std::move(cursorDrawable.error()));
    cursorPos[0] -= cursorOffset[0] * cursorScale;
    cursorPos[1] -= (cursorSize[1] - cursorOffset[1]) * cursorScale;
    auto setCursor = guiContext_.get().try_set_cursor(*cursorDrawable, cursorOffset, cursorScale);
    if (!setCursor)
        return std::unexpected(std::move(setCursor.error()));
    if (!*setCursor)
        return guiContext_.get().draw_drawable(*cursorDrawable, cursorPos, cursorScale);
    return {};
}

float ErrorScreen::interface_scale_() const {
    return guiContext_.get().interface_scale();
}

std::expected<unsigned, StarException> ErrorScreen::window_height_() const {
    return guiContext_.get().window_height();
}

std::expected<unsigned, StarException> ErrorScreen::window_width_() const {
    return guiContext_.get().window_width();
}

}  // namespace Star
