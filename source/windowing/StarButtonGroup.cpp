import std;
import star.format;
import star.json;
import star.casting;
import star.input_event;
import star.color;
import star.font;
import star.list;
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

namespace Star {

void ButtonGroup::set_callback(WidgetCallbackFunc callback) {
    callback_ = std::move(callback);
}

std::optional<std::reference_wrapper<ButtonWidget>> ButtonGroup::button(int id) const {
    auto link = buttons_.find_ref(id);
    if (!link)
        return {};
    auto owner = link->get().lock();
    if (!owner)
        return {};
    return as_ref<ButtonWidget>(*owner);
}

List<std::reference_wrapper<ButtonWidget>> ButtonGroup::buttons() const {
    List<std::reference_wrapper<ButtonWidget>> result;
    for (auto const& entry : buttons_) {
        if (auto owner = entry.second.lock()) {
            if (auto button = as_ref<ButtonWidget>(*owner))
                result.push_back(*button);
        }
    }
    return result;
}

std::size_t ButtonGroup::button_count() const {
    return std::ranges::count_if(buttons_,
                                 [](auto const& entry) { return !entry.second.expired(); });
}

int ButtonGroup::add_button(ButtonWidget& button, int id) {
    auto existingId = this->id(button);
    if (existingId != NO_BUTTON)
        return existingId;

    // If we are auto-generating an id, start at the last id and work forward.
    if (id == NO_BUTTON && !buttons_.empty())
        id = (std::prev(buttons_.end()))->first;

    while (buttons_.contains(id))
        ++id;

    buttons_[id] = button.weak_from_this();
    buttonIds_[button.weak_from_this()] = id;
    return id;
}

void ButtonGroup::remove_button(ButtonWidget& button) {
    auto link = button.weak_from_this();
    if (auto id = buttonIds_.find_ref(link)) {
        buttons_.remove(id->get());
        buttonIds_.remove(link);
    }
}

int ButtonGroup::id(ButtonWidget const& button) const {
    if (auto id = buttonIds_.find_ref(button.weak_from_this()))
        return id->get();
    return NO_BUTTON;
}

std::optional<std::reference_wrapper<ButtonWidget>> ButtonGroup::checked_button() const {
    for (auto const& entry : buttons_) {
        if (auto button = this->button(entry.first); button && button->get().is_checked())
            return button;
    }
    return {};
}

int ButtonGroup::checked_id() const {
    auto checked = checked_button();
    return checked ? id(checked->get()) : NO_BUTTON;
}

std::expected<void, StarException> ButtonGroup::select(int id) {
    auto b = button(id);
    if (!b)
        return std::unexpected(GuiException("Unknown button group id"));
    if (!b->get().is_checked())
        return b->get().check();
    return {};
}

std::expected<void, StarException> ButtonGroup::was_checked(ButtonWidget& self) {
    for (auto const& entry : buttons_) {
        if (auto button = this->button(entry.first); button && &button->get() != &self)
            button->get().set_checked(false);
    }
    if (callback_)
        return callback_(self);
    return {};
}

bool ButtonGroup::toggle() const {
    return toggle_;
}

void ButtonGroup::set_toggle(bool toggleMode) {
    toggle_ = toggleMode;
}

}  // namespace Star
