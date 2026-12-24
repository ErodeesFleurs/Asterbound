import std;
import star.format;
import star.list;
import star.map;
import star.widget;
import star.button_group;
import star.button_widget;

namespace Star {

void ButtonGroup::set_callback(WidgetCallbackFunc callback) {
    callback_ = callback ? std::make_shared<WidgetCallbackFunc>(std::move(callback)) : nullptr;
}

std::optional<std::reference_wrapper<ButtonWidget>> ButtonGroup::button(int id) const {
    if (auto entry = buttons_.find(id); entry != buttons_.end()) {
        if (auto button = entry->second.lock())
            return *button;
    }
    return {};
}

List<std::reference_wrapper<ButtonWidget>> ButtonGroup::buttons() const {
    List<std::reference_wrapper<ButtonWidget>> result;
    result.reserve(buttons_.size());
    for (auto const& [id, link] : buttons_) {
        if (auto button = link.lock())
            result.push_back(*button);
    }
    return result;
}

std::expected<int, StarException> ButtonGroup::register_button_(ButtonWidget& button, int id) {
    auto owner = std::static_pointer_cast<ButtonWidget>(button.weak_from_this().lock());
    if (!owner)
        return std::unexpected(GuiException("Button group members require shared ownership"));

    auto position = buttons_.end();
    if (id == NO_BUTTON) {
        if (!buttons_.empty()) {
            position = std::prev(position);
            id = position->first;
        }
    } else {
        position = buttons_.lower_bound(id);
    }

    while (position != buttons_.end() && position->first == id) {
        if (id == std::numeric_limits<int>::max())
            return std::unexpected(GuiException("Button group ID overflow"));
        ++position;
        ++id;
    }

    buttons_.emplace_hint(position, id, owner);
    if (button.checked_)
        invalidate_selection_();
    return id;
}

void ButtonGroup::unregister_button_(ButtonWidget const& button) {
    buttons_.remove(button.buttonGroupId_);
    if (button.checked_) {
        checkedButton_.reset();
        if (selection_ != Selection::Exclusive)
            selection_ = Selection::Dirty;
    }
}

void ButtonGroup::invalidate_selection_() {
    checkedButton_.reset();
    selection_ = Selection::Dirty;
}

int ButtonGroup::id(ButtonWidget const& button) const {
    return button.button_group().get() == this ? button.buttonGroupId_ : NO_BUTTON;
}

std::optional<std::reference_wrapper<ButtonWidget>> ButtonGroup::checked_button() const {
    if (selection_ == Selection::Dirty) {
        selection_ = Selection::Exclusive;
        for (auto const& [id, link] : buttons_) {
            if (auto button = link.lock(); button && button->checked_) {
                if (!checkedButton_.expired()) {
                    selection_ = Selection::Multiple;
                    break;
                }
                checkedButton_ = link;
            }
        }
    }
    if (auto button = checkedButton_.lock())
        return *button;
    return {};
}

int ButtonGroup::checked_id() const {
    auto checked = checked_button();
    return checked ? checked->get().buttonGroupId_ : NO_BUTTON;
}

std::expected<void, StarException> ButtonGroup::select(int id) {
    auto target = button(id);
    if (!target)
        return std::unexpected(GuiException("Unknown button group id"));
    if (target->get().is_checked())
        return {};
    return target->get().check();
}

std::expected<void, StarException>
ButtonGroup::check_(std::shared_ptr<ButtonWidget> const& button) {
    bool const next = !button->checked_;
    if (selection_ == Selection::Exclusive) {
        if (auto previous = checkedButton_.lock())
            previous->checked_ = false;
    } else {
        for (auto const& [id, link] : buttons_) {
            if (auto member = link.lock())
                member->checked_ = false;
        }
    }

    button->checked_ = next;
    checkedButton_ = next ? button : std::weak_ptr<ButtonWidget>{};
    selection_ = Selection::Exclusive;

    // Commit first: the callback may replace itself, select again or move the button.
    if (auto callback = callback_)
        return (*callback)(*button);
    return {};
}

}  // namespace Star
