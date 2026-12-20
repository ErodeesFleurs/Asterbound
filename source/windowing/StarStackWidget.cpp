import std;
import star.format;
import star.algorithm;
import star.string;
import star.list;
import star.map;
import star.widget;
import star.pane;
import star.stack_widget;

namespace Star {

std::expected<void, StarException> StackWidget::show_page(std::size_t page) {
    if (page >= members.size())
        return std::unexpected(GuiException("Stack page index out of range"));
    if (members[page] == shownPage_ && shownPage_->visibility() && !switching_)
        return {};
    return select_page_(members[page]);
}

std::expected<void, StarException> StackWidget::show_page(String const& name) {
    auto page = memberHash.find_ref(name);
    if (!page)
        return std::unexpected(GuiException::format("Unknown stack page: {}", name));
    if (page->get() == shownPage_ && shownPage_->visibility() && !switching_)
        return {};
    return select_page_(page->get());
}

std::expected<void, StarException> StackWidget::select_page_(std::shared_ptr<Widget> page) {
    if (switching_)
        return std::unexpected(GuiException("Recursive stack page selection"));
    auto owner = weak_from_this().lock();
    switching_ = true;
    auto finish = make_scope_exit([this] { switching_ = false; });
    auto const attachment = page->attachment_;
    bool const wasVisible = page->visibility();
    auto previous = shownPage_;
    bool const hide = previous && previous != page && previous->visibility();
    auto transition = [&]() -> std::expected<void, StarException> {
        if (hide) {
            if (auto hidden = previous->hide(); !hidden)
                return hidden;
            if (previous == shownPage_)
                if (auto pane = window())
                    pane->get().detach_input_(*previous);
        }
        // A virtual hide or show can remove and reinsert the same object.
        if (attachment == page->attachment_) {
            if (auto shown = page->show(); !shown)
                return shown;
            if (attachment == page->attachment_)
                return {};
        }
        return std::unexpected(GuiException("Stack page detached during selection"));
    };
    auto result = transition();
    if (!result) {
        if (!wasVisible && attachment == page->attachment_ && page->visibility()) {
            if (auto hidden = page->hide(); !hidden)
                result = std::unexpected(
                    result.error().with_related(hidden.error(), "Hiding failed stack page"));
        }
        if (hide && previous == shownPage_ && !previous->visibility()) {
            if (auto restored = previous->show(); !restored)
                return std::unexpected(
                    result.error().with_related(restored.error(), "Restoring stack page failed"));
        }
        return result;
    }
    shownPage_ = std::move(page);
    return {};
}

std::expected<void, StarException> StackWidget::added_(std::shared_ptr<Widget> page, bool moved) {
    if (moved) {
        shownPage_ = std::move(page);
        return {};
    }
    auto const attachment = page->attachment_;
    auto result = members.size() == 1 ? select_page_(page) : page->hide();
    if (!result && page->attachment_ == attachment)
        remove_child(*page);
    return result;
}

std::expected<void, StarException> StackWidget::add_child(String const& name,
                                                          std::shared_ptr<Widget> member) {
    bool const moved = member == shownPage_;
    if (auto added = Widget::add_child(name, member); !added)
        return added;
    return added_(std::move(member), moved);
}

std::expected<void, StarException>
StackWidget::add_child_at(String const& name, std::shared_ptr<Widget> member, std::size_t at) {
    bool const moved = member == shownPage_;
    if (auto added = Widget::add_child_at(name, member, at); !added)
        return added;
    return added_(std::move(member), moved);
}

bool StackWidget::remove_child(Widget& member) {
    if (shownPage_.get() != &member)
        return Widget::remove_child(member);
    auto it = std::ranges::find(members, shownPage_);
    return remove_child_at(it - members.begin());
}

bool StackWidget::remove_child(String const& name) {
    if (shownPage_ && shownPage_->name() == name)
        return remove_child(*shownPage_);
    return Widget::remove_child(name);
}

bool StackWidget::remove_child_at(std::size_t at) {
    if (at >= members.size())
        return false;
    if (members[at] == shownPage_) {
        shownPage_.reset();
        fallback_ = at;
    }
    return Widget::remove_child_at(at);
}

void StackWidget::remove_all_children() {
    shownPage_.reset();
    fallback_ = 0;
    Widget::remove_all_children();
}

std::expected<void, StarException> StackWidget::update(float dt) {
    // Removal cannot report a failed show. Select the neighbour on the next update.
    if (!shownPage_ && !members.empty()) {
        if (auto selected = show_page(std::min(fallback_, members.size() - 1)); !selected)
            return selected;
    }
    if (!pauseHidden_)
        return Widget::update(dt);
    if (!visible)
        return {};
    ChildTraversal children(*this);
    while (auto child = children.next()) {
        if (child->get().visibility())
            if (auto updated = child->get().update(dt); !updated)
                return updated;
    }
    return {};
}

}  // namespace Star
